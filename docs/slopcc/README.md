# slopcc — the Slopinux C compiler

Stage 8 work item #14 (D-064, D-095). `slopcc` is an original C compiler, so that
packages can be built from source on Slopinux itself. It is written from the C17
standard (ISO/IEC 9899:2018), the x86-64 System V ABI and the ELF specification. No
code from GCC, Clang, TCC, chibicc, lcc, 8cc, cproc, QBE or any other compiler,
assembler or linker is pasted, ported or transliterated (AGENTS.md §3).

**State (2026-12-20):** sub-items 14a — the lexer and the preprocessor (`slopcc -E`) —,
14b — the parser and syntax tree (`slopcc --dump-tree`, §5) —, 14c — semantic
analysis, types and layout (`slopcc -fsyntax-only`, `slopcc --dump-types`, §9) —,
14d — code generation for integer and pointer code (`slopcc -S`, `slopcc --dump-ir`,
§10), 14e — floating point (§13) —, 14f — variadic functions, structures by value, the
rest of the ABI, `__int128`, the builtins and `__asm__` (§14) —, 14g — the assembler
(`slopas`, §11) — and 14h — the static linker and the archiver (`slopld`, `sloparc`,
§12): every C source of Slopinux compiles to x86-64 assembly for GNU `as` or
`slopas`, the thread features added on 2026-12-19 included (D-200: `_Thread_local`,
`_Atomic` integers, the `__atomic_*` builtins, `__builtin_thread_pointer`,
`__builtin_trap`, `__asm__` outside a function; §10, §13, §14); `slopcc -c` runs
`slopas` (§15), and slopcc does not call `slopld`: the command `cc` runs both to turn C
files into a program (§21). The owner
answered the compiler questions on 2026-12-06 and 2026-12-07 (§1). ROADMAP.md Stage 8
criterion 12 and the plan below follow those answers; the wording the agents added to
make the criteria testable was approved as proposed on 2026-12-07 (§1 items 24-29).
**The compiler work was paused after 14c at the user's request (2026-12-07) and resumed
on 2026-12-12** with the second review rounds of 14a (the `-E` spelling of literals in
which a line splice leaves a trigraph, and the reserved uses of `__VA_ARGS__`; §4, §6,
D-095), 14b (a static assertion as a `for` statement's declaration; §5, D-111) and 14c
(§9, D-113); 14d followed (§10, D-140), then 14e (§13, D-143) and 14f (§14, D-144).
In parallel, sub-items 14g — the assembler `slopas` (§11, D-142) — and 14h — the static
linker `slopld` and the archiver `sloparc` (§12, D-141) — were implemented and tested
against GNU `as`, GNU ld and GNU ar. 14i (§15, D-145) joins the four: sloplibc and
libc-test built by slopcc's tools alone; it is merged (PR #212): CI on `c71a9d34`
passed the plan row's acceptance (libc-test of both slopcc builds on the host and in
QEMU, the comparison and the reproducibility check; §15), and the maintainer's review
of that head made the check and the comparison stricter.
14j (§17, D-149) builds every other C component and the components' C test programs the
same way (§17 names the test programs it leaves out), and since 2026-12-19 a CI job runs
the component suites on them (§2).
14k (§16, D-150) adds slopcc's trap-on-undefined-behaviour instrumentation and the
UBSan builds of the same build; implemented, not yet accepted (CI passed on
`195c207e`; two suites fail on the slopcc build as on 14j's, §2). **14l (§18, D-151) is done on its
branch; 14m (§19, D-152) is implemented on its branch, its suites in a CI job of their
own; 14n (§20, D-219), the SPAM packages, is implemented on its branch.**

## 1. Owner decisions (2026-12-06, D-095)

The first seven answers:

1. Language: a C subset large enough for Slopinux's own C code, not a new language.
2. Stage 8 counts the compiler as done when it builds sloplibc, slopbox and slopsh,
   the results pass their existing test suites, and it builds itself (self-hosting).
3. Written in C, so that it can compile itself.
4. Parts: preprocessor, compiler, assembler and static linker, all original.
5. Basic optimisation is required.
6. Delivered as a SPAM package (a build dependency that recipes declare), not part of
   the base image.
7. Work starts now, in parallel with the remaining SPAM work.

The answers to the follow-up questions of the 14a pull request (same day):

8. **Basic optimisation** is the fixed list — constant folding and propagation,
   dead-code elimination, register allocation — each with tests, **plus a measured
   gain**: the self-compiled compiler at least 2x faster and at least 25% smaller than
   when built without optimisation.
9. **Scope: all of Slopinux's C components**, not only sloplibc, slopbox and slopsh:
   slopinit, sloplog, slopcrypto, slopuser, slopnet, slophello and the C test programs
   build with slopcc and pass their suites too.
10. **GCC constructs:** slopcc supports all those the sources use — `__attribute__`, the
    `__builtin_*` functions, `__int128` and `__asm__` (a subset sufficient for the
    existing uses). No source is rewritten to avoid them.
11. **sloplibc's `.S` files** (two then, four since the thread library) are accepted by
    slopcc's assembler as they are.
12. **UBSan:** slopcc implements trap-on-undefined-behaviour instrumentation itself, so
    the UBSan trap builds are built with slopcc too (sub-item 14k).
13. **Commands:** separate `slopas` (assembler) and `slopld` (static linker) commands
    exist as well as `slopcc`; `slopcc` is the compiler and driver that invokes them.
    The archiver is its own command too, named **`sloparc`** (owner, 2026-12-07, item 23).
14. **Strictness:** where GCC accepts something the C standard does not require (extra
    tokens after `#else`/`#endif`/`#ifdef`, `$` in identifiers, `#pragma once`, a
    variadic macro called with no variable arguments, signed overflow and too-large
    constants in `#if`, directives inside macro arguments, backslash-space-new-line),
    slopcc reports an error. If a Slopinux source needs one of these, that is a finding
    to report, not a reason to relax slopcc silently.
15. **`__DATE__` and `__TIME__`** stay fixed to the epoch values; `SOURCE_DATE_EPOCH` is
    not followed.
16. **No default include directories**; build recipes pass the paths explicitly.
17. **"slopcc builds sloplibc"** means the C library `libsloplibc.a`; sloplibc's Rust
    interface crate (`sloplibc/rust/`) stays with rustc.

The answers to the two questions of the 14b review (same day, relayed the same way;
D-095 items 18–19):

18. **Empty parameter lists and old-style (K&R) definitions are accepted fully**, as
    C17 defines them: `int f();` declares a function without a prototype (distinct from
    `int f(void);`), and `int f(a, b) int a; char b; { ... }` is a definition with an
    identifier list and a declaration list. The tree distinguishes the three forms
    (§5); 14c implements their semantics (§7). The constraint violations of C17 6.7.6.3
    and 6.9.1 are errors.
19. **Every `#pragma` the sources do not use is an error**, from `#pragma` and from
    `_Pragma` alike, in `-E` and in the parser. Accepted are only the forms the sources
    use: `GCC diagnostic push`, `GCC diagnostic pop` and `GCC diagnostic ignored
    "STRING"` (§4). Pragmas in skipped groups are not looked at (C17 6.10.1p6).

The answers to the three questions of the 14c review and to the agents' proposals
(2026-12-07, relayed by the project member who forwards the owner's decisions; D-095
items 20-29):

20. **A function defined without a prototype, against a prototype type, follows the C17
    text** (6.7.6.3p15, third sentence), not GCC: with `int f(a) short a; {...}`,
    `int (*p)(double) = f;` is refused (`double` is not compatible with the promoted
    `short`, `int`), `int (*p)(int) = f;` is accepted; `int f() {...}` counts as an
    empty identifier list (no parameters). Implemented in 14c (§9).
21. **A prototype with `...` and an old-style definition with the same named parameters
    are compatible in both orders**, as the text gives (its rule for a definition asks
    only for as many parameters, and `...` is none; GCC refuses the prototype after the
    definition). Implemented in 14c (§9).
22. **What GCC `-pedantic-errors` refuses although C17 makes it no constraint is
    accepted; C17 is the reference:** casts between function pointers and `void *`, a
    qualified function type through a typedef (`const F f;`), `void main(void)`, a
    `_Noreturn` function that can return.
23. **The archiver is named `sloparc`.**
24. **"Built with slopcc alone" (criterion 12.4)** is shown by running the slopcc builds
    with a `PATH` that holds only the slop tools and the non-compiler build tools (in
    the test VM or a Slopinux image), so that any call of `gcc`, `cc`, `cpp`, `as`, `ld`
    or `ar` fails, and by checking that the recorded compile and link commands name only
    `slopcc`, `slopas`, `slopld` and `sloparc`.
25. **Self-hosting (criterion 12.5):** each stage links the `libsloplibc.a` (and
    `start.o`) compiled by the stage before it (stage 2 the one stage 1 built, stage 3
    the one stage 2 built), and the two archives must be byte-identical as well.
26. **The optimisation gain (criterion 12.6)** is measured on the workload "the stage-2
    `slopcc` compiles every C source of `libsloplibc.a` to objects": speed as the
    executed user-space instruction count (QEMU's instruction-counting plugin,
    deterministic, one run each) against the same compiler source built with
    optimisation off; size as the `.text` size of the `slopcc` binary; the thresholds
    (2x, 25%) are the owner's.
27. **Diagnostics without a location (criterion 12.1)** are only usage errors, an input
    that cannot be opened or read, a failure before any file is open, the "too many
    errors" line (§4) and the memory-limit message
    (`slopcc: error: memory limit of N bytes exceeded`).
28. **The C17 6.10.8.3 feature macros:** `__STDC_NO_VLA__`, `__STDC_NO_ATOMICS__` and
    `__STDC_NO_THREADS__` are defined (done in 14c), `__STDC_NO_COMPLEX__` since 14e;
    those features are not supported and no Slopinux source uses them.
    *Since then (D-200, not part of what the owners approved here):* sources use
    `_Atomic`, slopcc supports it in part, and `__STDC_NO_ATOMICS__` stays defined by the
    agent's choice, awaiting the owners.
29. **The order and the acceptance tests of the sub-items** are as in §2, with 14k
    (trap-on-undefined-behaviour instrumentation) after the component builds.

## 2. Plan

One pull request per sub-item, each with its own acceptance test. The criteria they
add up to are ROADMAP.md Stage 8 criterion 12. The order and the acceptance tests are
the agents' plan, approved by the owner on 2026-12-07 (§1 item 29); the scope they
implement is the owner's (§1).

| # | Sub-item | Acceptance test |
|---|---|---|
| 14a | Criteria and plan; component; lexer and preprocessor (`slopcc -E`) | `slopcc-test` (a case for every rule of C17 6.10, table in §6; every C17 6.10.3.5 example), `slopcc-diff` (token-identical to `gcc -E` with the real build's options on every C source an audited binary compiles), `slopcc-fuzz` (12,000 generated inputs, UBSan build, -E output read back, a sample through the binary) |
| 14b | Parser: declarations, declarators, types, statements, expressions, initializers, the GCC syntax the sources use (`__attribute__`, `__asm__`, `__int128`, `__builtin_*` calls) → syntax tree | every C source of every component (the `slopcc-diff` set) parses; a syntax-tree dump of hand-written cases matches exactly; malformed cases give FILE:LINE diagnostics; ≥ 10,000 generated inputs without crash or hang |
| 14c | Semantic analysis: scopes, types, conversions, integer constant expressions, `sizeof`/`_Alignof`/`offsetof`, struct and union layout of the x86-64 SysV ABI, `_Static_assert`, `__int128`, the attributes the sources use | `slopcc -fsyntax-only` accepts every C source above; size, alignment and member offsets of every struct and union in Slopinux's headers equal GCC's (generated probes); every constraint violation of a case list is diagnosed. From 14c `slopcc` defines `__STDC_NO_VLA__`, `__STDC_NO_ATOMICS__` and `__STDC_NO_THREADS__` (C17 6.10.8.3): variable length arrays and `<threads.h>` are not supported and no Slopinux source uses them; `_Atomic` is supported only as far as the sources use it and there is no `<stdatomic.h>` (D-200) |
| 14d | Code generation for integer and pointer code (x86-64, AT&T assembly text) and the SysV calling convention for scalars | a run-test corpus (`tests/slopcc/run/`) compiled by slopcc, assembled and linked by the GNU tools against sloplibc, gives the same output and exit status as the GCC build; calls between slopcc- and GCC-compiled functions in both directions |
| 14e | `float`, `double`, `long double` (x87), conversions, the floating-point builtins sloplibc uses | the run-test corpus with floating point; libc-test's float, math and printf-float parts pass with sloplibc's maths compiled by slopcc. Complex types are not supported (no source uses them) and `__STDC_NO_COMPLEX__` is defined from 14e |
| 14f | Variadic functions, structures passed and returned by value, the rest of the ABI, `__int128` arithmetic, every `__builtin_*` function and the `__asm__` subset the sources use | an ABI matrix (every argument class, by value and variadic) against GCC in both directions; each builtin and each `__asm__` use of the sources in a run test |
| 14g | Assembler **`slopas`** (its own command; ELF64 relocatable objects) for everything slopcc emits and for sloplibc's four `.S` files as they are (preprocessed by `slopcc -E` first) | for the run-test corpus and sloplibc's sources, objects from `slopas` and from GNU `as` have the same section contents, symbols and relocations; ≥ 10,000 generated assembler inputs |
| 14h | Static linker **`slopld`** (static `ET_EXEC`, no `PT_INTERP`) and the archiver **`sloparc`** (its own command; `.a` archives) | programs linked by `slopld` pass the ELF audit (ARCHITECTURE.md §4.1) and run like the GNU-linked ones; archives from the archiver are read by GNU `ld` and by `slopld`; ≥ 10,000 generated object/archive inputs |
| 14i | Building sloplibc's C library `libsloplibc.a` (and `start.o`) with slopcc, slopas and the archiver only | libc-test passes (normal and debug-allocator builds) with sloplibc and the test built, assembled and linked by slopcc's tools, on the host and in QEMU |
| 14j | Building every other C component and the C test programs with slopcc only: slopbox, slopsh, slopinit, sloplog, slopcrypto, slopuser, slopnet, slophello | each component's suite passes with the slopcc-built binaries (`slopbox-test`, `slopsh-test`, the slopinit, sloplog, slopcrypto, slopuser and slopnet suites, `slophello-test`), and the QEMU suites that boot them |
| 14k | Trap-on-undefined-behaviour instrumentation in slopcc (the checks the project's `UBSAN_FLAGS` ask GCC for: `-fsanitize=undefined,float-cast-overflow -fsanitize-trap=all`), so that the UBSan trap builds are built with slopcc | a case program per check (signed overflow, shifts, division, conversions, out-of-bounds indexes of arrays of known size, null and misaligned pointers, `__builtin_unreachable`, float-to-integer overflow, …) traps with the instrumentation and runs without it (no check for a missing return value: the row asked for one until the owners' decision of 2026-12-19, D-150); `ubsan-trap-run` and every UBSan suite of `make check` (libc-test, slopbox, slopsh, sloplog, slopuser, slopcrypto, slopnet, slopinit UBSan builds) and the UBSan QEMU suites pass with the slopcc-built UBSan binaries |
| 14l | Basic optimisation: constant folding and propagation, dead-code elimination, register allocation, and the measured gain (§1 item 8) | a test per transformation showing it on IR and on emitted code; the gain measured as in ROADMAP criterion 12.6 |
| 14m | Self-hosting | stage 1 = slopcc built by GCC; stage 2 = built by stage 1; stage 3 = built by stage 2; stage 2 and stage 3 (and the `libsloplibc.a` each links) are byte-identical and stage 2 passes every slopcc test |
| 14n | SPAM package | a `slopcc` package (`slopcc`, `slopas`, `slopld`, the archiver, sloplibc's headers, `libsloplibc.a`, `start.o`) built by `spam build`; a test recipe that declares it as a build dependency builds and runs a C program in QEMU (needs SPAM work item 11) |

Instrumentation (14k) comes after the components build (14i, 14j) because it needs the
whole code generator and is tested on their suites; optimisation (14l) comes after it so
that the instrumented builds are also tested with the optimiser, and before
self-hosting so that the fixed point of 14m includes the optimiser.

**State of the sub-items (2026-12-20):** 14a to 14e are done and merged into
`main`. 14d's acceptance test (§10): the run-test corpus gives the GCC
build's output and status, and calls cross between slopcc- and GCC-compiled code in both
directions (`tests/slopcc/run/abi.c.in`). 14e's
first acceptance test (§13): the run-test corpus with floating point (`float`,
`floatabi`) gives the GCC build's output, with calls in both directions. Its second test,
libc-test's float, math and printf-float parts with sloplibc's maths compiled by slopcc,
needed 14f and runs there (`slopcc-libc-math`, §14). 14f (§14, D-144, PR #211) is done and merged:
variadic functions, structures by value, the rest of the ABI, `__int128`, the builtins and
the `__asm__` subset; every real source compiles. 14g (`slopas`, §11, D-142, PR #187) is
done and merged: the objects of `slopas` and GNU `as` are the same for the run-test corpus,
sloplibc's `.S` files and GCC's assembly of every C source of the build. 14h (`slopld`,
`sloparc`, §12, D-141, PR #186) is done and merged, tested against GNU ld and GNU ar. 14i
(§15, D-145, PR #212) is done and merged: sloplibc's `start.o`, both libraries and
libc-test built by
slopcc, slopas, sloparc and slopld in a restricted environment, every recorded command
held to fixed forms and every file reproduced by a replay; under `qemu-x86_64` the
slopcc-built libc-test gives exactly the GCC build's output. CI booted both
slopcc-built libc-tests in QEMU and passed `slopcc-libc`; on `c71a9d34`, with D-145's
questions A and B decided and merged, all three jobs passed, `slopcc-libc-test`,
`slopcc-libc-compare` and `slopcc-libc-repro` among them (§15). 14j is merged (PR #217,
branch `stage8-14j-slopcc-components`, §17, D-149): every other C component
and the components' C test programs in the same build, their suites and QEMU boots
(§17). CI run 49096622584 on `96bae894` passed all three jobs: `make check` with
`slopas-diff`, `slopcc-libc`, the slopcc libc-tests, `slopcc-libc-compare` and
`slopcc-libc-repro` (the components' programs and images included), and `make
run-tests` with the seven slopcc QEMU suites (14i's two and 14j's five); the
maintainer approved PR #217 at that head ("merge after its base, #212"). Since the
owners' decisions of 2026-12-19 the component suites run on the slopcc build in a CI job
of their own, `make slopcc-components-test` (D-149 choice 1); three slopsh tests with a
1 MiB stack are left out of it, by name, and run on the `-O1` build since 14l (open question A),
and slopcrypto's branch audit has a second, reviewed list for slopcc's objects (choice
4). The thread features of `main`'s thread library (D-200, D-214) were added to
14a-14h on 2026-12-19 and merged here.
14k is implemented on its branch (`stage8-14k-slopcc-ubsan`, which merges 14j,
§16, D-150): a case program per implemented check traps with the instrumentation and
runs without it, as GCC's `UBSAN_FLAGS` build does; every real source compiles with the
checks; libc-test's UBSan build compiled by slopcc behaves like GCC's. CI run 49100100593 on `195c207e` passed
all three jobs: `make check` with `slopcc-ubsan-test` (4,103 checks, 702 of them traps),
`slopcc-ubsan-fuzz`, `slopcc-ubsan-sources` and `slopcc-ubsan-libc` (libc-test's UBSan
modes on x86-64), and `make run-tests` with the four UBSan QEMU suites of the slopcc
build, each far inside its deadline under KVM (§16); the maintainer approved PR #218 at
that head ("merge after its base, #217"). The branch has since merged 14j at
`635fa26d`, `f0bea241`, `43b5290e` and `6148996d`, and `main` with 14j in it at `ff3bf590`
(2026-12-20), with the thread library: the pointers of the `__atomic_*`
builtins are checked too, and the UBSan host suites run in the CI job `make
slopcc-components-test` beside 14j's. Its acceptance is still not met: slopsh's three
small-stack tests are left out there and run on the `-O1` build since 14l (§18). The suites whose time limits
fitted GCC's code have limits of their own since 2026-12-20 (§16 "The time limits"). A
missing return value is not checked (the owners' decision of 2026-12-19, D-150). 14l is
done on its branch (§18); 14m is
implemented, not yet accepted (2026-12-20, §19): stage 2 = stage 3 byte for byte with
the thread features and `slopcc -c`, and stage 2's build of every component equals stage
1's; stage 2 passed every slopcc suite in the CI jobs `make slopcc-stage2-suites` and `make
slopcc-stage2-opt-suites` on `65354e8f` (run 50599417993, 2026-12-20). 14n is
implemented on its branch (§20).

## 3. Design

### Pipeline

```
file.c ─► preprocessor ─► parser ─► semantic analysis ─► IR ─► optimiser ─► x86-64 code
          (14a, done)      (14b)        (14c)           (14d)    (14l)       (14d-14f, 14k)
                                                                               │ AT&T text
                                  static linker ◄── ELF64 .o ◄── assembler ◄┘
                                  slopld (14h)                   slopas (14g)
```

- **Commands (owner, 2026-12-06):** `slopcc` is the compiler and driver with the usual
  options (`-E`, `-S`, `-c`, `-o`, linking when none is given); `slopas` is the
  assembler and `slopld` the static linker, each a user-visible command; the archiver
  is a command too, `sloparc`. When asked to assemble (`-c`) or link,
  `slopcc` does what users of other C compilers expect: it writes the assembly text
  and invokes `slopas`, then `slopld` with sloplibc's `start.o` and `libsloplibc.a`.
  These are separate binaries (D-141, D-142), not one multi-call binary; slopcc
  invokes `slopas` for `-c` since 14i (§15), and there is no linking mode yet. The
  preprocessor keeps the whole translation unit in one arena and hands the parser a
  stream of tokens (`pp_next()`), so the compiler does not re-lex text.
- **Syntax tree, then IR.** The parser builds a typed syntax tree; semantic analysis
  annotates it. Code generation lowers each function to a small three-address IR on
  virtual registers, grouped in basic blocks (a control-flow graph). The optimiser works
  on that IR; the back end allocates registers (linear scan over the SysV registers is
  the planned allocator) and writes AT&T assembly text.
- **Assembly text between compiler and assembler.** It keeps 14d-14f testable with GNU
  `as` before `slopas` exists, lets `slopas` be tested against GNU `as` on identical
  input, and matches the syntax of sloplibc's `.S` files, which `slopas` accepts as
  they are (owner, 2026-12-06).
- **Object format:** ELF64 relocatable objects with the x86-64 relocation types the
  back end needs (`R_X86_64_64`, `PC32`, `PLT32`, `32S`, …); the linker produces static
  `ET_EXEC` binaries like the GNU link line in the Makefile (no PIE, no interpreter).

### Source rules

slopcc is written in the C it must compile: **plain C17, no GCC extensions** (no
statement expressions, `__attribute__`, `__builtin_*`, `typeof`, case ranges, binary
literals, zero-length arrays or inline assembly), no VLAs, no bit-fields, no floating
point, no `long double`, no `_Generic`, no compound literals. It does use `stdarg.h`
(for diagnostics), `_Static_assert`, designated-initializer-free static tables, struct
assignment, function-local static data and `snprintf`/`vsnprintf`. sloplibc's headers
it includes contain `__attribute__((format, noreturn))`, which slopcc supports
anyway (§1 item 10). It is compiled like every C component (Makefile
CFLAGS, static, ELF-audited, `-fanalyzer` clean, part of `repro-check`).

### Files

| File | Contents |
|---|---|
| `slopcc/main.c` | command line, output |
| `slopcc/driver.c`, `driver.h` | `-c`: running the `slopas` of slopcc's own directory (§15) |
| `slopcc/ccmain.c` | the command `cc`, which runs slopcc, slopas and slopld (§21); uses `tool.c` |
| `slopcc/arena.c`, `arena.h` | the capped arena every allocation comes from |
| `slopcc/pp.h` | preprocessor data structures and interfaces |
| `slopcc/source.c` | phases 1-2: reading files, trigraphs, line splices, line numbers |
| `slopcc/lex.c` | phase 3: preprocessing tokens, identifier table |
| `slopcc/directive.c` | phase 4: directives, conditional inclusion, `#include`, token source, public entry points |
| `slopcc/macro.c` | macro definitions and replacement |
| `slopcc/ppexpr.c` | `#if` expressions |
| `slopcc/ppout.c` | the `-E` text writer |
| `slopcc/diag.c` | diagnostics, allocation helpers |
| `slopcc/cc.h` | parser data structures (types, declarations, tree nodes) and interfaces |
| `slopcc/parse.c` | phase 7 token source (keywords, pragmas, lookahead), diagnostics, recursion limit, scopes, translation unit |
| `slopcc/literal.c` | integer, floating and character constants, string-literal concatenation (phases 5-7) |
| `slopcc/type.c` | type construction, the type a specifier list denotes |
| `slopcc/decl.c`, `decl.h` | declaration specifiers, declarators, type names, declarations, function definitions |
| `slopcc/tag.c` | struct, union and enum specifiers, tag scopes |
| `slopcc/init.c` | initializers with designators, `_Static_assert`, `_Alignas` |
| `slopcc/expr.c` | expressions |
| `slopcc/stmt.c` | statements and blocks |
| `slopcc/gnu.c` | `__attribute__` and `__asm__` |
| `slopcc/builtin.c` | the `__builtin_*` table and `__builtin_va_list` |
| `slopcc/dump.c` | the `--dump-tree` text |
| `slopcc/sema.h`, `sema.c` | semantic analysis (14c, §9): interfaces, entry point, diagnostics, attribute placement |
| `slopcc/stype.c` | type predicates, sizes, promotions, usual arithmetic conversions, compatible and composite types, `check_type()` |
| `slopcc/layout.c` | struct, union and enum layout, member index, enumerator values |
| `slopcc/cint.c`, `sfloat.c`, `sconst.c` | 128-bit constant arithmetic; floating constants converted to integers exactly; constant classes, folding, address constants |
| `slopcc/sexpr.c`, `sconv.c`, `sbinary.c`, `sbuiltin.c` | expressions: primary, postfix and unary operators and the dispatcher; conversions and the assignment rules; binary, conditional and assignment operators; the `__builtin_*` calls |
| `slopcc/sinit.c`, `sdecl.c`, `sstmt.c` | initializers; declarations, linkage, tentative definitions; statements and function definitions |
| `slopcc/tdump.c` | the `--dump-types` text |
| `slopcc/as.h`, `asmain.c`, `asutil.c`, `assym.c`, `asexpr.c`, `asparse.c`, `asdir.c`, `astab.c`, `astab.h`, `asinsn.c`, `aslayout.c`, `asobj.c`, `aself.h` | the assembler `slopas` (14g, §11): central header and limits; command line; diagnostics, arena helpers and growable arrays; sections and symbols; expressions; lines, labels and statements; directives; the instruction table; operand parsing and encoding; relaxation, addresses and fixups; the object writer; slopas's ELF additions to `elf.h` |
| `slopcc/elf.h` | ELF64 definitions shared by `slopas` (14g), `slopld` and `sloparc` (14h) |
| `slopcc/tool.c`, `elfobj.c`, `arread.c`, `arwrite.c`, `ld*.c` (but `ldata.c`, the code generator's static data, 14d), `arcmain.c` (and their headers) | the static linker `slopld` and the archiver `sloparc` (14h); one row each in §12, "Files" |
| `tests/slopcc/` | case runners and cases (`cases/` preprocessor, `parse/` parser, `sema/` semantic analysis), differential tests, whole-source tests, the GCC oracle (`oracle.py`), fuzz drivers |

## 4. The preprocessor (14a)

```
slopcc -E [-P] [-I dir] [-D name[=value]] [-U name] [-o out] file.c|file.S
```

`-E` is required. `-P` drops the `#line` markers. `-I` adds search directories in
order; there are **no default include directories** (owner, §1 item 16). `-D name`,
`-D name=value` and `-D 'name(params)=value'` define and `-U name` undefines, in
command-line order after the predefined macros. Each option is one line of the source
`<command line>`, read through phase 3 only, as GCC treats its `-D` values: no
trigraph replacement and no line splicing, so a value cannot run into the next
option. `-DA=x\` defines `A` as `x` followed by a stray `\` token (as GCC); a
new-line or carriage return in a value is a usage error. An input file whose name ends
in exactly `.S` is assembly source (below); no option selects this. Any other option, a second
input, standard input (`-`) and a missing option value end with exit status 2.

Errors in the input give one line per diagnostic, `FILE:LINE: error: MESSAGE` (the
presumed location after `#line`; `<command line>` and its line number for a `-D`/`-U`
option), exit status 1 and **no output at all** (nothing on standard output, no `-o`
file). The only diagnostics without a location are those that have none: usage
errors (`slopcc: ...`, exit status 2), an input file that cannot be opened or read
(`slopcc: error: cannot open FILE: REASON`, also too large or not a regular file), a
failure before any file is open (the arena cannot hold the initial tables; the input
nesting limit of the library interface) and the `slopcc: error: too many errors (20),
stopping` line after the 20th located error. `slopcc-test` checks the exact text of
every diagnostic of its `.err` cases, and `slopcc-fuzz` checks that every diagnostic
of every generated input is located and that their number equals the error count.

### Supported language (C17 5.1.1.2 phases 1-4, 6.4, 6.10)

- **Phase 1-2:** trigraphs are replaced (C17 still has them; `gcc -std=c17` does the
  same). Backslash-new-line is deleted anywhere; backslash-space-new-line is not a
  splice (GCC splices it with a warning; slopcc stays strict, §1 item 14). CR LF is
  read as a new-line. A non-empty file without a final new-line gets one. Refused:
  NUL bytes, a CR not followed by LF, a file ending in backslash-new-line and a file
  ending in a backslash without a new-line (the added new-line would make the same
  splice; GCC keeps the backslash as a token).
- **Phase 3:** all preprocessing tokens of 6.4: header names (in `#include` only),
  identifiers (ASCII letters, digits, `_`), pp-numbers, character
  constants and string literals with every prefix (`L`, `u`, `U`, `u8`), all
  punctuators including digraphs, and the single printable "other" characters
  (`@ $ \` \`). Comments are white space. Non-ASCII bytes are accepted only inside
  comments and literals. Refused with a located error, never split silently into
  several tokens: a universal character name outside a literal (`\u` or `\U` after
  an identifier or pp-number or starting a token; C17 allows them in identifiers,
  GCC accepts them) and `$` next to an identifier character (GCC accepts `$` in
  identifiers; slopcc stays strict, §1 item 14; for `.S` files see "Assembly source"
  below). In skipped groups and in `#error`
  both are tolerated, like other text there. An unterminated comment is fatal; an
  unterminated literal is an error (in a skipped group or `#error` it is tolerated).
- **Directives:** `#if #ifdef #ifndef #elif #else #endif #include #define #undef #line
  #error #pragma`, the null directive, and digraph `%:` spelling. Anything else
  (`#warning`, `#include_next`, `#ident`, `# 12 "f"` line markers, …) is an error in
  a processed group and ignored in a skipped one. Extra tokens after `#else`,
  `#endif`, `#ifdef`, `#ifndef`, `#undef`, `#include` and `#line` are errors.
- **Macros:** object-like and function-like, `#`, `##`, placemarkers, variadic
  macros with `__VA_ARGS__`, rescanning, the no-recursion rule, redefinition only
  when identical (6.10.3p2). C17 constraints are errors: missing white space after an
  object-like macro name, `#` not followed by a parameter, `##` at either end,
  `__VA_ARGS__` anywhere but the replacement list of a variadic macro (6.10.3p5: also
  as the name of `#define` or `#undef`, a parameter name, in `#ifdef`, `#ifndef`,
  `defined`, an evaluated `#if` or `#elif`, `#include`, `#line`, `#pragma` or
  `_Pragma`, a macro argument, ordinary text, a `-D` or `-U` option and the result of
  `##`; not in skipped groups; not in `#error` text either, which is tolerated like
  other text there — *the agent's choice, awaiting the owners*: GCC diagnoses it there
  and C17 can be read as forbidding it, D-095; table in §6), a variadic macro invoked
  without an
  argument for `...` (C17 6.10.3p4; GCC accepts that without `-pedantic`), an
  invalid paste result, a `#` result that is not a valid string literal.
- **`#if`:** full integer constant expressions in `intmax_t`/`uintmax_t` with C's
  conversions; `defined X` and `defined(X)` (also when produced by a macro, like
  GCC); identifiers are 0. Signed overflow, division by zero, out-of-range shifts, a
  left shift of a negative value, an evaluated comma operator, floating constants and
  integer constants without a type are errors; unevaluated operands are not checked.
  Plain character constants are supported (char is signed); wide, UTF and
  multi-character constants are refused.
- **`#include`:** `"..."` searches the including file's directory, then the `-I`
  directories; `<...>` searches the `-I` directories; absolute names are used as
  given; the computed form (6.10.2p4) is supported. A file whose whole content is one
  `#ifndef NAME … #endif` group is recorded as guarded by NAME and not read again
  while NAME is defined. **`#pragma once` is refused** with a diagnostic: Slopinux's
  sources do not use it, and silently ignoring it would change the meaning.
- **`#pragma` and `_Pragma`:** only the forms Slopinux's sources use are accepted —
  `GCC diagnostic push`, `GCC diagnostic pop` and `GCC diagnostic ignored "STRING"`
  (§1 item 19) — and passed on unchanged as `#pragma` lines; every other pragma
  (`STDC`, `pack`, `message`, an empty one, another `GCC` form, extra tokens) is an
  error naming its text, from `#pragma` and from `_Pragma` alike, so `-E` and the
  parser refuse the same inputs. A pragma in a skipped group is not looked at. Pragma
  tokens are not macro-replaced. The operand of `_Pragma` is, however: `_Pragma(STR)` with `#define STR "x"` gives
  `#pragma x`, because the operator is recognised after macro replacement of its
  operand (C17 6.10.9 does not say; GCC 16.2.1 gives the same result with `-E` and
  when compiling — checked 2026-12-06, contrary to the review's expectation that it
  refuses it). Destringizing turns `\\` into `\` and `\"` into `"` and drops an `L`
  prefix (case `pragma-destringize`). Cases: `pragma`, `pragma-refused`, and
  `std-6.10.9-pragma`, whose pragma from the standard's example is refused.
- **`#line`** (6.10.4): a decimal line number from 1 to 2147483647 and an optional
  string literal. The file name may contain the escapes the `-E` writer produces — `\\`,
  `\"` and octal escapes (`\101`); other escapes (`\n`, `\x41`), an octal escape of 0
  or above 255, a prefixed literal and extra tokens are errors.
- **Predefined macros:** `__FILE__`, `__LINE__` (the line of the macro name for a
  multi-line invocation), `__STDC__` 1, `__STDC_VERSION__` 201710L,
  `__STDC_HOSTED__` 0, `__DATE__` "Jan  1 1970" and `__TIME__` "00:00:00" (fixed so
  that output is reproducible; C17 6.10.8.1 allows a fixed date when the date is not
  available), the target identity `__x86_64__`, `__x86_64`, `__LP64__`, `_LP64`,
  `__CHAR_BIT__`, and the macros sloplibc's `stdint.h`, `stddef.h` and `math.h` use
  (`__INTn_TYPE__`, `__UINTn_TYPE__`, `__INTn_MAX__`, `__UINTn_MAX__`, `__INTn_C`,
  `__UINTn_C`, the `INTPTR`, `UINTPTR`, `INTMAX`, `UINTMAX`, `SIZE` and `PTRDIFF`
  variants, `__SIZE_MAX__`, `__LONG_MAX__`) with GCC's values for x86-64 Linux.
  `__GNUC__`, `__linux__` and the other GCC macros are **not** defined. None of the
  environment macros of C17 6.10.8.2 (`__STDC_ISO_10646__`, `__STDC_UTF_16__`, …) and
  of the conditional feature macros of 6.10.8.3 only those of the features slopcc
  refuses are defined, by the sub-item that decides the feature (owner, §1 item 28;
  that `__STDC_NO_ATOMICS__` stays defined while `_Atomic` is supported in part is the
  agent's choice, awaiting the owners, D-200):
  `__STDC_NO_VLA__`, `__STDC_NO_ATOMICS__` and `__STDC_NO_THREADS__` are 1 since 14c,
  `__STDC_NO_COMPLEX__` is 1 since 14e; `__STDC_IEC_559__` stays undefined, as with GCC
  for this target (GCC defines none of the `__STDC_NO_*` macros; no source uses them). `__DATE__`
  and `__TIME__` stay fixed (owner, §1 item 15). Only the
  standard macros (`defined`, `__FILE__`, `__LINE__`, `__DATE__`, `__TIME__`,
  `__STDC__`, `__STDC_VERSION__`, `__STDC_HOSTED__`) are protected from `#define`
  and `#undef`.

### Assembly source (`.S`, D-214)

When the main file's name ends in `.S`, the whole translation unit, its includes too, is
preprocessed as assembly source. A `.S` file that a C source includes is read as C.
Two things differ from C:

- `__ASSEMBLER__` is predefined as 1, so that a header can hide its C declarations.
- A `$` directly before an identifier or a number is a token of its own. The identifier
  is an ordinary one and is macro-replaced, and the `-E` output keeps the `$` next to
  what replaces it.

| Input, with `N` defined as 56 | `.S` | C |
|---|---|---|
| `$N`; `N` replaced by several tokens, or by none | `$56`; `$1 + 2`; `$` | error |
| `$name` (not a macro), `$134`, `$$N` | unchanged; `$$56` | error |
| `$`, `$$`, `$ N`, `$-16`, `$(N)` | accepted | accepted |
| `#x` of `$N` | `"$N"` | error |
| `a$b`, `a$`, `1$`, `x$N`, `1$N`, `$N$N`, `$L"x"` | error | error |
| the same, joined by macro replacement: `G(a)$N`, `G(1)$` with `#define G(x) x`; `$LS` with `#define LS L"x"` | error at the `$` or the literal | `$N` and `$LS`: error; `G(1)$`: `1 $` |
| `$ ## x` | error: not a valid token | error: not a valid token |
| `$` in `#if`, or as a macro name | error | error |

White space between the two keeps them apart (`G(a) $N`), including across an empty
argument: with `#define PAIR(x, y) x y`, `PAIR(a,)$N` gives `a $56`.
GCC accepts the rows "`a$b` …", "the same …" and "`$ ## x`"
in a `.S` file. It also accepts lines like
`# comment`, a lone `'`, and `#y` where `y` is not a parameter; slopcc refuses those as in
C, because no Slopinux source uses them. The `-E` output of a `.S` file reads back as the
same tokens when it is again preprocessed under a `.S` name.

### Macro replacement algorithm

Original design, from C17 6.10.3. Expansion works on token streams: an invocation is
replaced by its substituted replacement list, pushed back in front of the input, so
rescanning sees the replacement followed by the rest of the source (6.10.3.4). The
no-recursion rule uses **hide sets**: every token carries the set of macro names it
must not expand. Replacing an object-like macro X adds X to the hide set of the X
token; replacing a function-like macro F uses the intersection of the hide sets of
the F token and the closing parenthesis, plus F. A name in its own hide set is never
replaced again, wherever it goes later. Arguments are collected unexpanded; those not
next to `#` or `##` are fully replaced on their own before substitution (6.10.3.1).
While looking for the `(` after a function-like macro name the preprocessor reads
through new-lines but stops at a directive, which then runs normally; a directive
inside macro arguments is a fatal error (6.10.3p11 makes it undefined). The `-E`
writer inserts a space wherever two tokens would otherwise lex as one token (for
example `+` `+`, `.` `.` `.`, `L` `"s"`, `/` `/`). Only the kinds of the two tokens and the
characters where they meet decide that, never their length.

### `-E` output

Tokens keep the line they came from (the macro name's line for a replacement). With
markers, a jump of up to 8 lines is written as empty lines, anything else as
`#line N "FILE"`; with `-P` each source line that produced tokens is one output line.
Tokens are separated by one space where the source had white space or where they
would otherwise paste together; `#pragma` lines are written as such.

The output reads back — through `slopcc -E` again — as the same tokens: a space
separates tokens that would form a trigraph across their boundary (`?` `?` `=`), a
backslash before `u`/`U` and a `$` next to an identifier character; inside a string
literal or character constant, a `?` that follows a `?` and precedes a trigraph
character is written as the escape sequence `\?` (C17 6.4.4.4), which has the same
value — trigraphs are replaced in phase 1 and lines spliced in phase 2, so
`"?\`+new-line+`?="` is the literal `"??="`, which written as such would read back as
`"#"` (also in an accepted `#pragma GCC diagnostic ignored "..."`, case
`trigraph-splice`; a `#pragma` body outside a literal: below);
file names in markers and in `__FILE__` write that `?` as `\077`; a stray `\`
token at the end of a line is followed by `/**/`, so the new-line does not become a
line splice; file names in markers are escaped (`\\`, `\"`, octal for control bytes)
as `#line` reads them back; and a `#` (or `%:`) that macro replacement puts first on a
source line stays on the current output line instead of starting one, where it would
read back as a directive (C17 6.10.3.4p3 says it is none; GCC writes it at the start
of a line). The one case that cannot be written readably is such a `#` when no output
line is open — at the very start of the output or right after a `#pragma` line —
because nothing may precede it on its line; `pp_write_text()` then returns 1 instead
of 0 (the text is still written; `slopcc -E` exits 0). `slopcc-test` reads back the
output of every accepted case and `slopcc-fuzz` that of the generated inputs.

The writer (`put_text` in `slopcc/ppout.c`) also separates two such `?` with a space
when they are in a `#pragma` body outside a literal. That output exists only on the 14a
branch. From 14b on, every pragma but the three `GCC diagnostic` forms is refused before
anything is written (§1 item 19, D-111), and an accepted form has only identifiers
outside its one string literal, so no accepted input reaches that code here: ordinary
tokens cannot contain `??` outside a literal (`?` tokens next to each other are
separated by the boundary check instead), and no other directive body goes through
`put_text`. A trap put into that code on 2026-12-12 was not reached by `slopcc-test`,
`slopcc-fuzz` or `slopcc-diff`, and it fired as soon as the pragma check was switched
off. The code stays (14a owns it; its case there covers it).

GCC 16.2.1 writes such literals unchanged (`"??="`); its output is not re-readable
(preprocessed again it gives `"#"`, and the build's `-Werror` rejects the trigraph). For
these inputs slopcc's `-E` output keeps the value and is therefore not spelled like
`gcc -E` (criterion 12.2 asks for token-identical output); no Slopinux source contains
one, so `slopcc-diff` is unaffected. This is the agent's choice, awaiting the owners
(D-095, review round of 2026-12-12, with the alternatives).

### Memory and limits

Everything of a translation unit is allocated from one arena with a **256 MiB cap**;
reaching it is a fatal error, never a crash. Further limits (each a fatal error with
FILE:LINE): source file 16 MiB, `#include` depth 64, 4096 `#include`s executed,
`#if` nesting 256, 256 macro parameters, argument pre-expansion nesting 256 (this
bounds the C stack), `#if` expression nesting 256, 4,000,000 macro expansions, and 20
errors. `#include` refuses anything that is not a regular file (a FIFO or device can
neither hang nor flood it); files are opened with `O_NONBLOCK|O_NOCTTY|O_CLOEXEC`.

Each limit has a test (§6), with two that the `slopcc` binary cannot reach:
- **4,000,000 macro expansions:** every expansion allocates at least a token (64
  bytes) and a hide-set node (16 bytes), so the 256 MiB arena stops any input after
  about 3.3 million expansions. The limit guards the library interface (a larger
  arena); `slopcc-fuzz` reaches it in-process with a 1 GiB arena.
- **"macro replacement list too long"** (more than 2^28 tokens in one `#define`) is an
  overflow guard for the size computation: a 16 MiB file holds at most about 16.7
  million tokens, so no input reaches it, and it has no test.

## 5. The parser (14b)

```
slopcc --dump-tree [-I dir] [-D name[=value]] [-U name] [-o out] file.c
```

Preprocesses like `-E` (same options, no `-P`), parses the translation unit and writes
the syntax tree as text. Errors give `FILE:LINE: error: MESSAGE` lines, exit status 1
and no output. A `.S` input file is refused with exit status 2: only `-E` reads assembly
source (D-214). Design decisions: D-111.

### What the parser does and what 14c does

The parser implements the grammar of C17 6.4.4-6.4.5 (constants and string literals,
phases 5-7), 6.5 (expressions), 6.7 (declarations), 6.8 (statements) and 6.9 (external
definitions), plus the GCC syntax the sources use (below). It builds:

- **types for every declaration** (`struct type`): the specifier list's type with the
  declarator's derivations applied inside out; struct, union and enum types point to
  one `struct tag` each, so the tag is the identity;
- **scopes** (C17 6.2.1): ordinary identifiers and tags are bound while parsing, in file,
  block, function-prototype and function scope (selection and iteration statements
  and their substatements are blocks). A C parser needs this to tell a typedef name
  from another identifier, so every identifier in an expression points to its
  declaration (`decl`), every typedef name and tag to its declaration;
- **the tree** (`struct node`): expressions, initializers, statements, declarations,
  function definitions; every node has its file and line, and expression nodes keep
  their operands as written (no conversions are applied), which the trap-on-undefined-
  behaviour instrumentation of 14k needs.

The parser reports the errors it finds while doing that: the grammar (syntax errors),
an undeclared identifier, an invalid constant, an invalid combination of type
specifiers, two storage classes, a tag redefined in the same scope or used as the
wrong kind, `enum E` before its definition, an empty member, enumerator or initializer
list. Everything else is semantic analysis (14c): the types of expressions,
conversions, lvalues, integer constant expressions and their values (array sizes,
bit-field widths, enumerator values, case labels, `_Static_assert`), `sizeof`,
`_Alignof`, `offsetof`, layout, compatibility of redeclarations, labels and `goto`
targets, where an attribute may apply, `case` outside `switch` and the other
constraints of C17 6.5-6.9. Among them is C17 6.8.5p3: the declaration of a `for`
statement declares only objects with storage class `auto` or `register` (the parser
accepts `for (static int i = 0; ...)` and `for (typedef int T; ...)`, which GCC
refuses). A static assertion as that declaration is exempt from 6.8.5p3, because it
declares no identifier; the parser accepts it (below), and 14c evaluates it.

### Supported language

- **Declarations:** every specifier combination of C17 6.7.2p2 (order free); storage
  classes, `_Thread_local`, `inline`, `_Noreturn`, `_Alignas` (type or expression),
  `const`/`volatile`/`restrict`, `_Atomic` as a qualifier (D-200: `_Atomic T x`, in any
  order with the other specifiers); struct and union with bit-fields (also unnamed and
  zero-width), anonymous struct/union members, flexible array members;
  `_Static_assert` at file scope, in a block, in a member list and as the declaration
  of a `for` statement (a static assertion declares no identifier, so the constraint of
  C17 6.8.5p3 does not apply to it); enum with values and a trailing comma; declarators
  of any shape (pointers with qualifiers, arrays with `static` and qualifiers in
  parameters, functions with prototypes and `...`), abstract declarators; typedef
  names; initializers with nested lists, designators (`.m`, `[i]`, chains) and a
  trailing comma; function definitions; `__func__` (C17 6.4.2.2: every function body
  declares it as `static const char __func__[N]` initialized with the function's
  name, so it has a type and a declaration like any other identifier).
- **Function declarators, three forms** (§1 item 18): a prototype `f(int a)` or
  `f(void)`; an empty list `f()`, a declaration without a prototype; and an identifier
  list `f(a, b)`, allowed only in a function definition and followed by a declaration
  list (an old-style definition). The tree keeps them apart. An identifier list is
  recognised when its first identifier is not a typedef name in scope and is followed
  by `,` or `)`; otherwise the list is a parameter type list (so `f(T)` with `T` a
  typedef is a prototype). Errors (C17 6.7.6.3p3, 6.9.1p5-6): an identifier list
  outside a definition, a typedef name or a repeated name in the list, a declaration
  of a name not in the list, a parameter declared twice, a storage class other than
  `register`, an initializer, a declaration without a declarator, a listed parameter
  without a declaration (there is no implicit `int`), and declarations after a
  prototyped definition's declarator.
- **Scopes of statements:** a selection or iteration statement is a block, and so is
  each of its substatements (C17 6.8.4p3, 6.8.5p5): a tag or an enumeration constant
  declared in a controlling expression or a `for` clause ends with the statement, and
  one declared in a substatement ends with that substatement. A tag defined in a
  parameter list or a statement's expression is dumped with the scope it belongs to.
- **Tags:** a struct or union definition inside its own member list (`struct S {
  struct S { int a; } m; }`) is an error (C17 6.7.2.3p1: a type's content is defined
  at most once); the same tag defined again in an inner scope is a new
  type.
- **Typedef names:** an identifier is a type specifier when it names a typedef in the
  current scope and no type specifier came before it (so `unsigned T` declares `T`);
  every declared identifier is in scope from the end of its declarator, so
  `T T = sizeof(T);` takes the size of the new variable; an enumeration constant is
  in scope after its enumerator and can hide a typedef; in a parameter declaration
  `int (T)` with `T` a typedef is a function taking `T` (6.7.6.3p11); a statement
  that starts with an identifier followed by `:` is a label even when the identifier
  names a typedef.
- **Expressions:** all of C17 6.5 including compound literals, `_Generic`, casts,
  `sizeof` of expressions, types and compound literals, `_Alignof`. The left operand
  of an assignment must be a unary expression (`a + b = c` and `c ? a : b = d` are
  syntax errors); `(a + b) = c` parses (not an lvalue: 14c).
- **Statements:** all of C17 6.8; `else` binds to the nearest `if`. An `else if`
  chain and a run of labels (`case 1: case 2: L:`) are parsed in a loop and stored
  flat (the arms of one `N_IF`, the labels of one statement), so their length does not
  count towards the nesting limit.
- **Constants:** integer constants get their type from the C17 6.4.4.1 table (no
  extended integer types: a constant that fits no listed type is an error); floating
  constants are checked (decimal and hexadecimal, suffixes) and keep their spelling
  (14e computes their values, §13); character constants (plain one char, signed; `L`, `u`, `U`); string
  literals with every prefix, concatenated (u8 with plain is u8; different wide
  prefixes, or u8 with a wide one, are an error), escapes and universal character
  names decoded, UTF-8 for wide literals.
- **Pragmas:** the preprocessor accepts only the three `GCC diagnostic` forms (§4,
  §1 item 19); the parser drops them, as they only concern GCC's warnings.
- **`__asm__` outside a function** (D-200): `__asm__ ( string-literal ) ;` only, an
  `N_ASM` item of the translation unit with just its template. As GCC's documentation
  says for a basic asm, the template goes to the assembler as it is, without `%`
  substitution. Qualifiers and operands there are errors.
- **Attributes:** written where GCC accepts them and kept in source order: in the
  specifiers of a declaration (`d->attrs`), after a declarator (`d->attrs_after`,
  dumped as `[after: ...]`), after `struct`/`union`/`enum` in a definition, after a
  member or an enumerator, on a null statement. An attribute after the declarator of
  a function definition is an error, as in GCC ("attributes should be specified before
  the declarator in a function definition"); an attribute on a `struct`, `union` or
  `enum` that is not defined there (`struct __attribute__((packed)) S *p;`) is an
  error, because GCC silently ignores it there (GCC 16.2.1, also with `-Wall
  -Wextra`); an attribute inside a declarator (after `*`) and `asm inline` are "not
  supported yet" (no source uses them).
- **Function specifiers and parameters:** `inline` and `_Noreturn` (C17 6.7.4p1:
  only in the declaration of a function identifier) and `_Thread_local` (6.7.6.3p2:
  `register` is the only storage class) in a parameter declaration are errors.
- **Refused** (each a located error): implicit `int`, an empty translation unit,
  `;` at file scope, `[*]` (variable length arrays; whether an array size is a
  constant is checked in 14c), `_Complex` and `_Imaginary` (optional in C17), the
  `_Atomic ( type-name )` specifier and `_Atomic` inside a declarator (D-200: no source
  uses them), multi-character character constants (as in `#if`),
  empty initializer braces, empty structs and enums, nested function definitions,
  binary constants and every other GCC extension the sources do not use.

### GCC constructs in the sources

The owner decided that slopcc supports the GCC constructs the sources use (§1 item 10).
The parser reads all of them; this list is every use (all components and test
programs), first taken on 2026-12-06 and re-derived for the 14b review, on
2026-12-13 after `main`'s allocator came in, and on 2026-12-19 after its thread library
(D-200), by searching every tracked `*.c` and `*.h` outside `slopcc/` and
`tests/slopcc/` for `__attribute__`, `__builtin_`, `__int128`, `__asm__`/`asm`,
`__atomic_`, `__sync_`, `_Atomic`, `_Thread_local`, `#pragma`, `_Pragma` and GCC's other
keywords (`__thread`, `__typeof__`, `__extension__`, `__inline__`, `__restrict__`,
`__label__`, …; none used), with the sub-item that gives it meaning in code:

| Construct | Where | Parsed as | Code (sub-item) |
|---|---|---|---|
| `__attribute__((noreturn))` | `sloplibc/include/stdlib.h` (`exit`, `abort`), `unistd.h` (`_exit`), `sloplibc/src/startup.h`, `slopsh/shell.h` | attribute on the declaration | 14c (checks), 14d (no return path) |
| `__attribute__((format(printf, N, M)))` | `sloplibc/include/stdio.h` (8), `slopbox/common.h`, `slopinit/logfwd.h`, `slopnet/slopnet.h` | attribute with archetype and indexes | none (14c may check format strings) |
| `__attribute__((noinline))` before a function definition | `slopsh/pipeline.c`, `slopsh/word.c` (2) | attribute on the definition | 14l (the optimiser must not inline it) |
| `__attribute__((fallthrough));` | `slopnet/dhcp.c` | attribute on a null statement | none |
| `__builtin_va_list`, `__builtin_va_start`, `va_arg`, `va_end`, `va_copy` | `sloplibc/include/stdarg.h` | predefined typedef `struct __va_list_tag [1]` (SysV ABI); builtin calls, `va_arg` with a type name | 14f |
| `__builtin_offsetof` | `sloplibc/include/stddef.h` (`offsetof`) | builtin with a type name and a member designator | 14c (constant) |
| `__builtin_huge_val`, `huge_vall`, `inff`, `nan`, `nanf`, `nanl` | `sloplibc/include/math.h`, `sloplibc/src/math*.c` | builtin calls | 14e |
| `__builtin_isnan`, `isinf`, `isfinite`, `isnormal`, `signbit`, `fpclassify` | `sloplibc/include/math.h` macros | type-generic builtin calls | 14e |
| `__builtin_clzl`, `bswap16`, `bswap32` | `sloplibc/src/math-trig.c`, `math-scale.c`, `inet.c`, `malloc.c` | builtin calls | 14f |
| `__builtin_ctzl`, `__builtin_memcpy` | `sloplibc/src/malloc.c`, `malloc-debug.h` (`memcpy` only) | builtin calls | 14f |
| `__builtin_add_overflow`, `sub_overflow`, `mul_overflow` | `slopsh/arith.c` | type-generic builtin calls | 14f |
| `__builtin_unreachable` | `tests/sloplibc/ubsan-trap.c` | builtin call | 14f, 14k (trap) |
| `__int128`, `unsigned __int128` | `slopcrypto/src/fe25519.c`, `tests/toolchain/audit/static-libgcc.c` | integer types `TY_INT128`, `TY_UINT128` | 14c (rank above `long long`), 14f (arithmetic) |
| `__asm__("..." : outputs : inputs)` | `sloplibc/src/math.c` (`sqrtsd`, `"=x"`/`"x"`), `sloplibc/src/xpair.h` (`fsqrt`, `"=t"`/`"0"`) | `N_ASM` with template, operands, clobbers | 14f |
| `__asm__ volatile(...)` | `tests/sloplibc/libc-test-mtrans.c` (`fnstcw`, `"=m"`), `tests/toolchain/probe.c` (`syscall`, register constraints, clobbers) | `N_ASM`, volatile | 14f |
| `__asm__("...");` outside a function | `tests/rust/optional-init.c` (a table with `tls_probe@dtpoff`) | `N_ASM` item of the translation unit, template only | 14f, 14g |
| `__builtin_trap` | `rust-port/platform.c` | builtin call | 14f |
| `__builtin_thread_pointer` | `rust-port/platform.c` | builtin call, `void *` | 14f |
| `__atomic_load_n` (`RELAXED`, `ACQUIRE`), `__atomic_store_n` (`RELEASE`) | `sloplibc/src/exit.c`, `mutex.c`, `pthread.c`, `stdio.c`, `thread.c`, `userdb.c`, `tests/sloplibc/libc-test-pthread.c`, `libc-test-stdio.c`, `libc-test-thread.c` (on `int`, `unsigned long` and function pointers), `tests/rust/optional-init.c` (on a `volatile int`) | type-generic builtin calls | 14c (types), 14f |
| `__atomic_exchange_n` (`ACQUIRE`, `RELEASE`), `__atomic_compare_exchange_n` (strong, `ACQUIRE`/`RELAXED`) | `sloplibc/src/mutex.c` | type-generic builtin calls | 14c, 14f |
| `__atomic_add_fetch`, `__atomic_sub_fetch` (`RELAXED`, `RELEASE`, `ACQ_REL`) | `sloplibc/src/pthread.c`, `thread.c`, the three test files above | type-generic builtin calls | 14c, 14f |
| `_Atomic` (C17, optional) on an `enum` member and a `uintptr_t` object, read and assigned | `sloplibc/src/stdio-impl.h`, `tests/sloplibc/libc-test-thread.c` | qualifier `Q_ATOMIC` | 14c, 14d |
| `_Thread_local` (C17), static and external, also block-scope `static` and with `_Alignas` | 14 files of `sloplibc/src`, `tests/sloplibc`, `tests/rust/optional-init.c` | `decl->thread_local` | 14c, 14d |
| `#pragma GCC diagnostic push`, `pop`, `ignored "-W..."` (28 lines) | `slopbox/fs.c`, `slopbox/sort.c`, `slopinit/main.c`, `slopinit/rescue.c`, `slopinit/supervise.c`, `slopsh/functions.c`, `tests/sloplibc/libc-test-process.c`, `tests/sloplibc/malloc-test-probe.c` | accepted by the preprocessor (the only pragmas it accepts, §4), dropped by the parser | none |
| `_Pragma("GCC diagnostic ...")` (5 uses, in macros) | `tests/sloplibc/libc-test-file.c` | as `#pragma` | none |

The `__builtin_*` table (`slopcc/builtin.c`) also has the members of these families
that the sources do not use yet (`huge_valf`, `inf`, `infl`, `clz`, `clzll`,
`ctz`, `ctzll`, `bswap64`), each with its signature for 14c. Other attributes (`packed`, `aligned`)
are read and kept because later stages honour them; any other attribute is an error.
Not supported yet (diagnosed `error: not supported yet: ...`, used by no source):
`asm goto`, an asm label on a declaration.

### Limits

Each is a fatal `FILE:LINE` error with a test (§6); together with the 256 MiB arena of
§4 they bound time, memory and the C stack on any input:

- **nesting: 512 levels**, counted by `enter()`/`leave()` (`slopcc/parse.c`) in twelve
  functions: `parse_statement`, `parse_assign`, `parse_const_expr`, `parse_cond`,
  `parse_cast`, `parse_unary`, `parse_type_name`, `parse_alignas`, `declarator`,
  `function_suffix` (a parameter list), `init_list` and `struct_body`. Every cycle of
  the parser's call graph goes through one of them while it counts — between its
  `enter()` and its last `leave()` — except two bounded ones: `parse_binary` calls
  itself once per precedence level (at most 10 times between two `parse_cast` calls),
  and `parse_declaration` calls `function_definition` only at file scope.
  `slopcc-parse-test` checks this on the source (it reads the call graph of the
  parser's files and fails on any other cycle of uncounted calls) and feeds each of
  38 recursive constructs 200,000 levels deep to both builds. The cycles, each with
  the function that counts it:
  - expressions: `parse_unary` → `sizeof`/`++`/`--` → `parse_unary`, and
    `parse_unary` → `&`/`*`/`+`/`-`/`~`/`!` → `parse_cast` → cast → `parse_cast`
    (counted by themselves); `parse_cast` → `parse_unary` → `postfix_tail` (no cycle
    of its own);
    `parse_primary` → `(` → `parse_expr` → `parse_assign`; `parse_cond` →
    `parse_cond`; `postfix_tail` → subscript or call arguments → `parse_expr` /
    `parse_assign`; `_Generic`, the builtins and `asm` operands → `parse_assign`;
    `_Alignof`/`sizeof`/a cast/a compound literal → `parse_type_name`; a compound
    literal → `init_list`;
  - declarations: `declarator` → `(` → `declarator`; `declarator` → `function_suffix`
    → parameter declaration → `parse_specifiers` → `declarator`; array size →
    `parse_assign`; `parse_specifiers` → `_Alignas` → `parse_alignas` →
    `parse_type_name` → `parse_specifiers`; `parse_specifiers` → struct → `struct_body`
    → member → `parse_specifiers`; enum, bit-field width, `_Static_assert` and
    attribute arguments → `parse_const_expr`;
  - initializers: `parse_initializer` → `init_list` → `parse_initializer`; designator
    → `parse_const_expr`;
  - statements: `parse_statement` → compound, `if`, `switch`, `while`, `do`, `for`,
    labelled statement → `parse_statement`; a declaration in a block → `parse_declaration`
    → initializer/declarator (counted as above). `else if` chains and label runs are
    loops (above), so they do not nest;

  C17 5.2.4.1 asks for 127 blocks and 63 parentheses;
- **tree depth: 1024**, exactly: the depth of a leaf (an identifier, a constant, a
  string, a type without derivations) is 1, and every other expression node, type,
  designator, initializer item and list is one more than the deepest thing it points
  to that a walk visits — operands, type operands (a cast's or `sizeof`'s type),
  designator expressions, initializer values, a type's base, array size and parameter
  types (a named struct or a typedef name is a leaf; a typedef's copy keeps its depth).
  So every later recursive walk over expressions and types is bounded by 1024 frames.
  `slopcc-parse-test` tests the boundary for every kind of tree (accepted at 1024,
  refused at 1025): binary chains, designators, `offsetof` designators, `_Generic`
  associations, pointer types, array sizes, casts and `_Alignas` types. Left-
  associative chains (`a + b + c ...`) are built in a loop but make deep trees, so a
  sum of more than 1023 operands is refused;
- 1024 parameters, 1024 arguments of a call, 16384 members, 16384 enumerators,
  8,000,000 tokens (the arena usually stops first; the type specifier counters in
  `struct specs` are `unsigned`, so they cannot wrap before this limit, issue #363),
  16 MiB code units of one string.
  After the flattening of `else if` chains and label runs, these and the arena bound
  every remaining list the parser builds: the number of statements in a block, of
  declarators in a declaration, of items in an initializer list and of strings in a
  concatenation are bounded only by the token limit and the arena, each built in
  linear time (`_Alignas` and attribute lists are appended at their tail; tested with
  200,000 items);
- 20 errors (as in §4), 200 "not supported yet" diagnostics.

Error recovery: a syntax error is fatal (no cascades, and every parsing loop ends
because the token source returns end of input from then on); the other errors above
let parsing continue.

### Tree dump

`--dump-tree` writes one construct per line, children indented by two spaces;
expressions fully parenthesized on one line with every identifier written as
`NAME@LINE` of the declaration it refers to (so scoping is visible), types in words
read inside out (`array[3] of pointer to function(int) returning char`), struct,
union and enum types as `struct NAME@LINE` (where the tag was first declared), typedef
names as `NAME@LINE`, locations as `LINE` or `FILE:LINE` outside the main file. The
format is the test oracle of `tests/slopcc/parse/*.tree`; `slopcc/dump.c` documents it.
Function types are written in their form: `function(a: int) returning int` (a
prototype), `function(void) returning int`, `function() returning int` (no
prototype), `old-style function(a: int, b: char) returning int` (an old-style
definition: the parameters in identifier-list order with their declared, unpromoted
types). Attributes are listed in source order, `[after: ...]` for those after a
declarator. String literals write every code unit outside printable ASCII as a
hexadecimal escape of the unit's width (`\x41`, `\x0041`, `\x00000041`) and close and
reopen the literal (`"\x00" "bc"`) when a hex digit follows, so the text reads back as
the same units; a character constant of type `int` (plain, `L`) prints its value
signed (`'-1'`), a `u` or `U` one unsigned. A function body starts with `implicit LINE
__func__: array[N] of const char` and its initializer; an `if` with `else if` arms
prints each arm as `else if LINE: COND` with its `then:`; a statement with several
labels prints one label line each, then the statement once; a static assertion prints
`static_assert LINE: EXPR, "MESSAGE"`, under `init:` when it is a `for` statement's
declaration; a tag defined in a parameter list or a statement's scope prints `(scope:
parameters LINE)` or `(scope: statement LINE)`.

## 6. Tests

| Target | What |
|---|---|
| `slopcc-test` | `tests/slopcc/test_slopcc.py`: every `tests/slopcc/cases/*.c.in` and `*.S` with exact expected output (`.out`), expected tokens (`.tok`, used for the standard's examples) or exact diagnostics and status 1 (`.err`); the output of every accepted case is read back (`slopcc -E` of its `-E` output must give the same tokens); the lines of every accepted `*.S` case must be those of `$(CC) -E -P` (indentation, repeated spaces and empty lines ignored), which shows a space after `$`; the `-E` output of `trigraph-splice` and of `trigraph-file-name` (every trigraph a splice can leave in a `#line` file name and `__FILE__`) preprocessed again by `slopcc -E` and by `$(CC) -E` with the build's `CFLAGS` (minus `-MMD -MP`) must keep the value of every literal and the `#line` file names (escape sequences decoded); plus generated cases: usage errors (also a new-line in a `-D` value), `-o`, the file names that are and are not assembly source, the spacing of tokens of 1 to 5,000 bytes, phase 1-2 bytes (NUL, lone CR, CR LF, backslash-new-line and backslash at end of file), the limits (16 MiB file, `#include` depth 64, 4096 `#include`s, `#if` depth 256, 256 macro parameters, argument nesting 256, expression depth 256, runaway expansion against the 256 MiB arena, 20 errors; the two exceptions of §4 "Memory and limits"), FIFO and directory includes; all run on `slopcc` and on its UBSan trap build `slopcc-ubsan` |
| `slopcc-diff` | `tests/slopcc/diff_gcc.py`: the runs are the real build's compile commands (`make -n -B` of every ELF-audit stamp, which executes nothing): every C and assembly (`.S`) source an audited binary compiles — every component, every variant (`-DSLOP_MALLOC_DEBUG=1`, `-DSLOPLOG_TEST`, …), every test program — preprocessed by `$(CC) -E` with that command's options (minus the ones that write files, so GCC gets the build's predefined macros: `-O2`, `-fno-pie`, …) and by `slopcc -E` with its `-I`/`-D`/`-U` options; compared as token sequences (white space and line markers ignored), the first difference printed. Commands whose options give GCC the same predefined macros (`-dM`) run once. For a `.S` file, the `slopcc -E -P` text and the file itself, both assembled by `$(CC) -c`, must also give byte-identical objects. It fails if a C or `.S` source under a component directory is compiled by no audited binary (except the five listed in `NOT_BUILT` with their reasons: the two files of the toolchain probe and three deliberately non-conforming ELF-audit fixtures; and the case inputs of `slopcc-test`), if a required component has no run, or if there are fewer than `MIN_RUNS` runs (224 on 2026-12-06, after `main` added `sloplibc/src/at.c`; 236 with the parser's 11 sources and `tests/slopcc/parse-fuzz.c`, 14b; 332 on 2026-12-19, after `main` came in and with the 4 runs of `.S` files; 347 with 14c's sources; 356 with 14d's; 358 with 14e's; 362 with 14f's; 365 with `main` merged again and 14h's; 374 with 14d's and 14h's together; 376 with 14e's too; 388 with 14g's too; 392 with 14f's too; 393 with 14i's; 394 with 14k's `lcheck.c`) |
| `slopcc-fuzz` | `build/bin/slopcc-pp-fuzz` (UBSan traps, preprocessor in-process): interface checks first (the input-nesting limit of `pp_push_file`, `pp_push_buffer` and `pp_push_command_line` gives a diagnostic; the expansion limit is reached with a 1 GiB arena); every input file preprocesses without error; then 12,000 generated inputs (token soup with directives, macro definitions, broken literals and comments, splices, trigraphs, splices that leave a trigraph in a literal, stray bytes, universal character names, `$`, exponential expansions, deep nesting, half of it as assembly source; and real sources, sloplibc's `.S` files among them, with random mutations) under an 8 MiB arena. Checked for each input: `pp_write_text()` fails exactly when errors were reported; every diagnostic is `FILE:LINE: error: ...` and their number equals the error count; under 30 s per input; the `-E` output reads back as the same token sequence (a `\?` the writer puts into a literal counts as `?`; every accepted token-soup input, every 4th accepted mutated source; those few whose output must start a line with a `#` from macro replacement, §4, are counted instead); every 97th input gives the same result again; every 40th input also goes through the real `slopcc` binary, which must give the same output and status 0, or status 1, no output and the same diagnostics (inputs that only the 8 MiB limit rejects are skipped). A hang fails by `timeout 600` |
| `slopcc-parse-test` | `tests/slopcc/test_parse.py` (14b): first a check on the source: the call graph of the parser's files must have no cycle of calls outside a counted nesting level except the two bounded ones (§5, Limits). Then every `tests/slopcc/parse/*.c.in` with its exact tree (`.tree`, status 0; 20 cases) — declarators read inside out, every specifier combination, typedef names and their scopes (hiding in inner blocks, `T T = sizeof(T)`, enumeration constants, `int (T)` parameters), statement scopes (`scopes`), `sizeof`/cast/compound-literal ambiguity, the dangling `else`, flat `else if` chains and label runs (`chains`), labels named like typedefs, struct/union/enum and tag scopes, initializers and designators, every operator's precedence and associativity, constants and their types, statements, functions, `__func__` (`func`), the three function forms and old-style definitions (`oldstyle`), static assertions at file and block scope and as a `for` statement's declaration (`for-static-assert`), `_Generic`, the GCC constructs with attribute positions and the thread features of D-200 (`threads`); every malformed translation unit of `parse/malformed.cases` (118: old-style constraint violations, malformed static assertions in a `for` statement, implicit `int`, bad specifier combinations, nested tag redefinitions, attributes GCC ignores or refuses, function specifiers on parameters, assignment to a non-unary expression, undeclared names, invalid constants and literals, unknown attributes, refused pragmas, the not-yet-supported asm forms, the refused forms of `_Atomic` and file-scope `__asm__`, the atomic builtins' argument counts, …) with exact diagnostics and status 1; generated cases for the command line (a `.S` file is refused), `-o`, every limit of §5, 38 recursive constructs 200,000 levels deep, 100,000-long `else if` chains, `case` runs and label runs, the tree-depth boundary for 8 kinds of tree, 200,000-item `_Alignas` and attribute lists (linear time), and 255 to 258 repetitions of 13 specifier spellings covering all 12 type specifier counters, with their exact diagnostics. All on `slopcc` and `slopcc-ubsan` (554 checks) |
| `slopcc-parse` | `tests/slopcc/parse_sources.py` (14b): every run of `slopcc-diff` except those of `.S` files (every C source of every component and test program with its build's `-I`/`-D`/`-U` options) plus the four C sources of `NOT_BUILT` with their own options, through `slopcc --dump-tree`: each must exit 0 without diagnostics, and no "not supported yet" diagnostic is allowed. GCC is the oracle for the declarations (`tests/slopcc/oracle.py`): every file-scope declaration and typedef and every member of a file-scope struct or union that a name reaches (a named tag, a typedef of an anonymous tag, the parent of an anonymous member) is checked with `_Static_assert(__builtin_types_compatible_p(__typeof__(NAME) *, CTYPE *))`, pointer types so that qualifiers and array element types count, against the type slopcc read (written back as C by `tests/slopcc/treetypes.py`), at least `MIN_ORACLE` (43,000) checks; every declaration and type name it cannot check is counted by class and printed (block-scope declarations, bit-fields, members of unreachable anonymous tags, types not expressible from the dump, old-style parameters, type names in casts, `sizeof`, `_Alignof`, compound literals, `_Generic`, `va_arg`, `offsetof`) |
| `slopcc-parse-fuzz` | `build/bin/slopcc-parse-fuzz` (UBSan traps; preprocessor, parser and dump in-process): the C sources of `slopcc-fuzz` unchanged without error, then 12,000 generated inputs — a quarter each: grammar-directed random programs (thread-local and atomic objects, atomic builtins, file-scope `__asm__`, static assertions among the declarations and as a `for` statement's declaration; a quarter of them damaged by deleted, repeated or inserted tokens); C token soup, some of it deep nesting of one of 29 recursive constructs up to the input size; mutated sources; well-formed standard C programs that the parser and, from 14c, semantic analysis must accept — under a 64 MiB arena; checked: `cc_parse()` fails exactly when errors were reported, an accepted input dumps, every diagnostic is located and their number equals the error count, under 30 s per input, every 97th input gives the same tree and diagnostics again. Every fourth standard C program is saved and `tests/slopcc/fuzz_gcc_check.py` requires `gcc -std=c17 -pedantic-errors -fsyntax-only` to accept it (at least 500). A hang fails by `timeout 900` |
| `slopcc-sema-test` | `tests/slopcc/test_sema.py` (14c, §9): every `tests/slopcc/sema/*.c.in` with its exact analysed tree (`.types`, status 0, and `-fsyntax-only` silent) — conversions, pointers, constants, layout, initializers, declarations, statements, builtins and `_Generic`; the thread features of D-200 (`threads`; each object type and kind of value the `__atomic_*` builtins take is in `valid.cases`, with the result types); the function declarator forms and qualified array types (`functions`), constant-expression errors in every constant class (`const-errors`), null pointer constants and null pointer values (`null-pointers`), a static assertion as a `for` statement's declaration (`for-static-assert`), overriding initializers (`init-override`: braced lists, strings and scalars over earlier designators and the reverse, union members, bit-fields, brace elision, unknown sizes, anonymous members, compound literals, struct values and zero-fill elements, dropped side effects), array designators whose expressions grow the initializer frame stack from 16 to 32, 64 and 128 frames (`init-frames`); every case of `sema/constraints.cases` (119: one or more constraint violations each, every diagnostic of §9 at least once) with exact diagnostics and status 1, through `-fsyntax-only` and `--dump-types`; generated cases for the command line, `-o`, the aggregate nesting limit (1024 levels accepted with brace elision through all of them, the next rejected), array and struct sizes that overflow, and every input-controlled sequence with 200,000 items: a switch of 200,000 cases (and one duplicate), one run of 200,000 `case` labels and one of 200,000 labels, an `else if` chain of 200,000 arms, 200,000 labels and gotos, a chain of 200,000 typedefs, 200,000 redeclarations of an object and of a function, 200,000 statements, 200,000 tentative definitions, a 200,000-element initializer, 50,000 overriding initializers into 16,384 unions in scattered order; at the parser's lower limits: 16,384 enumerators each defined by the previous one, a struct of 16,384 members each accessed and one initialized with designators, 1024 parameters compared and passed; 150,000 designated elements in reverse order (200,000 exceed the preprocessor's token memory). the 46 programs of `sema/valid.cases` accepted (`-fsyntax-only` silent, `--dump-types` without error) and the 16 of `sema/gcc-differences.cases` given their stated verdicts; also the frame stack oscillating at depth 16 over 200,000 elided elements, 100,000 designators into 16,384 members, 16,384 enumerators each sized by a struct definition using the previous one, and `_Generic` at its limit (1024 associations accepted, 1025 refused). All on `slopcc` and `slopcc-ubsan` (836 checks) |
| `slopcc-sema` | `tests/slopcc/sema_sources.py` (14c): the runs of `slopcc-diff` except those of `.S` files, plus the C sources of `NOT_BUILT`, through `slopcc --dump-types` and `-fsyntax-only`: each must exit 0 without diagnostics and with no node typed `<error>` or `<none>` in its dump (`MIN_RUNS` + 4 at least); a source in `EXCEPTIONS` would have to give exactly its listed diagnostics (there is none). GCC is the oracle (`tests/slopcc/oracle.py`, the parser's, extended) on the preprocessed source of every run: `sizeof`, `_Alignof` and `offsetof` of every member of every file-scope struct and union (named by tag, by a typedef, by `__typeof__` of an object or member of the type), the first bit and width of every bit-field (an object with the bit-field set to all ones is put in a section of an object file, its bytes read with `objcopy`/`readelf`; nothing runs), every enumerator's value and enum's compatible type, the completed type of every file-scope object, function and typedef, and the value of every `sizeof`, `_Alignof` and `__builtin_offsetof` of a type name anywhere in the source whose types file scope can name (at least `MIN_ORACLE`, 5,400 checks); the same oracle on the `sema/*.c.in` cases; and every program of `sema/wrong.cases` (235, one violation each) must be rejected by `$(CC) -std=c17 -pedantic-errors` and by slopcc on the given line, every program of `sema/valid.cases` (46, regression cases of wrong rejections and pinned acceptances) accepted by both, and every program of `sema/gcc-differences.cases` (16) given slopcc's stated verdict and the opposite one by GCC. What cannot be named at file scope is counted and listed |
| `slopcc-sema-diff` | `tests/slopcc/sema_diff.py` (14c): fixed-seed generated probe programs. 3,000 expressions over variables of every arithmetic and pointer type (bit-fields, enums, qualified, atomic and thread-local objects, arrays, calls, `__atomic_*` builtins) and 3,000 integer constant expressions: the lines slopcc rejects must be those `$(CC) -std=c17 -pedantic-errors` rejects; each type slopcc gives must satisfy `__builtin_types_compatible_p(__typeof__(E), T)`, each integer constant value `(unsigned __int128)(E) == V` (compiled with `-Werror=overflow`, so a value slopcc computes as defined must not overflow in GCC either); each evaluation slopcc calls undefined must be rejected by GCC with `-Werror -Woverflow -Wshift-overflow=2 …` (every one, one compile each). Expressions whose value GCC types as a bit-field (its own narrow types, §9) are counted, not compared. 600 generated structs and unions (every member type, arrays, nested and anonymous members, bit-fields of every width, unnamed and zero-width, flexible array members, `_Alignas`, `packed`, `aligned`) checked with `oracle.py`. 1,500 generated cases of the function declarator forms (two declarations of one function, each a prototype, also with `...`, a `()` declaration, an old-style, prototype or `()` definition, with parameters of every promotable and non-promotable type, then a call with any number and types of arguments or an initialization of a function pointer of another form), one per line: the lines slopcc rejects must be the lines GCC rejects (slopcc runs on 4 lines at a time, below its 20-error limit), except the two classes the owner decided against GCC (§9), counted by name. 1,200 generated static objects of nested struct, union, array and bit-field types whose initializers override one another (designator chains into what braced lists, strings or scalars initialized, braced lists and strings over designated members, other union members, brace elision, positional items, also right after array designators whose index expressions analyse compound literals nested up to 100 levels or of struct types with initializers of their own): the bytes computed from slopcc's elements (applied in order on zeroed memory) must equal the bytes GCC puts in the object (section `.slopprobe`, read with `objcopy` and `readelf`) |
| `slopcc-sema-fuzz` | `build/bin/slopcc-sema-fuzz` (`tests/slopcc/sema-fuzz.c`; UBSan traps; preprocessor, parser, analysis and `--dump-types` in-process): the C sources unchanged without error, then 12,000 generated inputs — type-directed random programs (structs with bit-fields and attributes, enums, initializers with designators, constant expressions with overflow, functions with switch, goto, loops and typed expressions, builtins, thread-local and atomic objects, `__atomic_*` calls on every integer type they take, `_Generic`, compound literals; half of them with a deliberately ill-typed choice in about one in twelve places) and mutated sources — under a 64 MiB arena; checked: parsing and analysis fail exactly when errors were reported, an accepted input dumps, every diagnostic is located and their number equals the error count, under 30 s per input, every 97th input gives the same dump and diagnostics again. A hang fails by `timeout 900`. Every fourth type-directed program is saved with slopcc's verdict and `tests/slopcc/sema_fuzz_gcc_check.py` requires `gcc -std=c17 -pedantic-errors` (not `-w`, which silences its pedantic errors) to agree, except for counted classes where slopcc is strict by the owner's decision (bit-fields of other integer types, an evaluated out-of-range floating conversion in a constant expression, static initializers that 6.6 does not make constant but GCC folds), separately counted classes of the refusals D-200 lists as the agent's choices awaiting the owners (forms of `_Atomic`, objects, values and memory orders of `__atomic_*`; a refusal D-200 does not list, such as an arithmetic value or a plain integer object, fails the check) and of two D-113 lists (an evaluated shift by the width or more, an evaluated integer overflow, each only on a line where GCC warns about that operation), where the owner decided against GCC on 2026-12-07 (a prototype against a function defined without one; casts between function pointers and `void *`, qualified function types, `void main`; the generator produces none of these today, but they would be counted, not silent) or GCC is stricter than C17 (`(char)1e3`, or an undefined shift under unary `+`, `-` or `~`, in an operand of an integer constant expression that is not evaluated, only if GCC accepts the program with an equivalent there, §9) |

The assembler suites (`slopas-test`, `slopas-diff`, `slopas-fuzz`, 14g) are described
in §11, "Tests".

The linker and archiver suites (`slopld-test`, `slopld-diff`, `sloparc-test`,
`slopld-fuzz`, 14h) are described in §12, "Tests".

**Naming rule for test inputs.** A C file that is test data (a case, a parser or
code-generator input, deliberately invalid code) is named `NAME.c.in`, never `NAME.c`:
`make analyze` (`scripts/analyze.sh`) compiles every `*.c` in the tree with the project's
warnings as a program source. Headers included by cases keep `.h` (nothing discovers
`*.h`, and C17 6.10.3.5 example 4 builds the name `vers2.h`), and assembly cases are
`NAME.S`, because the name selects the mode; real programs such as
`tests/slopcc/pp-fuzz.c` keep `.c` and are analysed. `slopcc-test` fails on a `*.c` under
`tests/slopcc/cases/`.

The C17 examples typed in from the standard: 6.10.3.3 (`hash_hash`), 6.10.3.4 (`f(2)(9)`),
6.10.3.5 examples 1-7 (example 4 with its `#include`), and 6.10.9 (`_Pragma` from a
macro).

On the arm64 Mac of D-070, `slopcc`, its UBSan build, its fuzz drivers and every
slopcc suite run in the x86-64 `slopinux-dev:latest` container (emulated by Docker
Desktop); on 2026-12-12 all of them ran there directly. Earlier sessions used the
x86-64 test VM with the same results (see the handoff below); it is needed only for
suites of other components whose binaries the emulation cannot run. CI runs everything
on real x86-64.

### C17 6.10 rules and their cases

Criterion 12.2 asks for a case for every directive and macro rule of C17 6.10. Each row
is a subclause or paragraph of the standard (5.1.1.2 and 6.4 for the phases before it);
the cases are `tests/slopcc/cases/NAME.c.in`, plus the generated cases of
`test_slopcc.py` (marked *gen*).

| C17 | Rule | Cases |
|---|---|---|
| 5.1.1.2 p1 (1) | trigraphs, CR LF, NUL and lone CR refused | `trigraph`, `utf8`; *gen* NUL byte, lone CR, CR LF |
| 5.1.1.2 p1 (2) | line splices; final new-line; backslash at end of file; a splice that leaves a trigraph in a literal (after phase 1, so not replaced) | `splice`, `comments`, `trigraph-splice`, `trigraph-file-name`; *gen* no final new-line, backslash-new-line at EOF, backslash at EOF, two passes of `trigraph-splice` and `trigraph-file-name` |
| 5.1.1.2 p1 (3), 6.4 | preprocessing tokens, comments, header names, other characters; UCNs refused, and `$` next to a name or number (in C input) | `tokens`, `comments`, `digraph`, `utf8`, `stray-byte`, `unterminated-comment`, `unterminated-literal`, `ucn`, `dollar` |
| (D-214) | assembly source: `$` before a name or number, `__ASSEMBLER__`, includes, what stays refused; C input unchanged | `asm-dollar`, `asm-dollar-errors`, `asm-joined`, `asm-joined-literal`, `asm-apart`, `asm-strict`, `asm-include`, `asm-not-c`, `asm-not-c-dollar`, `dollar-after-macro`; *gen* file names |
| 6.10 p1-p4 | directive syntax, `%:`, directive names, non-directives and invalid directives | `invalid-directive`, `digraph`, `if-basic` (`#` with a comment), `cond-errors` |
| 6.10 p5 | only space and tab inside directives (form feed and vertical tab are errors there) | `directive-space`, `if-basic` (`# if` with spaces) |
| 6.10.1 p1 | `#if` integer constant expression, `defined X` and `defined(X)` | `if-expr`, `if-errors` |
| 6.10.1 p2-p3 | `#ifdef`, `#ifndef`, `#elif`, `#else` | `if-basic`, `define-undef`, `cond-errors` |
| 6.10.1 p4 | macro replacement in `#if`, identifiers are 0, `intmax_t`/`uintmax_t`, `defined` from a macro | `if-expr`, `if-errors`, `defined-macro` |
| 6.10.1 p5-p6 | skipped groups: only directive names processed, unterminated text tolerated, `#elif` not evaluated | `if-basic`, `elif-outer`, `unterminated-if` |
| 6.10.2 p2-p3 | `<...>` and `"..."` search, fall-back from `"..."` to `<...>`, search order | `include`, `include-order`, `include-angle-local`, `include-missing` |
| 6.10.2 p4 | computed `#include` | `include`, `include-bad` |
| 6.10.2 p6 | nesting limit | `include-self`; *gen* `#include` depth, `#include` count, FIFO, directory |
| (guard detection) | the include-guard shortcut never changes the output | `include`, `guard` |
| 6.10.3 p1-p2 | identical redefinition only | `define-undef`, `define-errors` |
| 6.10.3 p3 | white space after an object-like macro name | `define-errors` |
| 6.10.3 p4 | argument count; variadic macros need an argument for `...` | `args-errors`, `variadic` |
| 6.10.3 p5-p6 | `__VA_ARGS__` only in the replacement list of a variadic macro (table below); unique parameters | `define-errors`, `va-args-reserved`, `va-args-pragma`, `va-args-cmdline`, `va-args-line`, `va-args-error`, `va-args-skipped` |
| 6.10.3 p7-p9 | object-like replacement | `object`, `predefined` |
| 6.10.3 p10 | function-like macros, `(` after new-lines and directives | `function`, `peek-directive`, `name-include-end` |
| 6.10.3 p11 | argument collection; directives in arguments refused; arguments end with the file | `function`, `args-directive`, `args-unterminated`, `args-include-end` |
| 6.10.3 p12 | variadic arguments | `variadic`, `va-paste-empty` |
| 6.10.3.1 | argument pre-expansion | `function`, `rescan`, `std-6.10.3.5-ex3` |
| 6.10.3.2 | `#` operator | `stringize`, `define-errors`, `std-6.10.3.5-ex4`, `std-6.10.3.5-ex7` |
| 6.10.3.3 | `##` operator, placemarkers | `paste`, `paste-invalid`, `va-paste-empty`, `std-6.10.3.3-hash-hash`, `std-6.10.3.5-ex5` |
| 6.10.3.4 | rescanning, no recursion (hide sets), result not a directive | `rescan`, `object`, `norec-rparen`, `hash-bol`, `std-6.10.3.4-rescan`, `std-6.10.3.5-ex3` |
| 6.10.3.5 | scope, `#undef`, the examples 1-7 | `define-undef`, `std-6.10.3.5-ex1-2` … `ex7`, `std-6.10.3.5-ex6-valid`/`-invalid` |
| 6.10.4 | `#line` | `line`, `line-errors`, `line-name` |
| 6.10.5 | `#error` | `error`, `ucn` |
| 6.10.6 | `#pragma`: the three accepted forms, every other pragma refused, skipped groups not looked at (and `#pragma once` refused) | `pragma`, `pragma-refused`, `pragma-bad`, `pragma-once` |
| 6.10.7 | null directive | `if-basic` |
| 6.10.8.1 | mandatory predefined macros, `__LINE__` across lines | `builtin`, `line-multiline`, `predefined` |
| 6.10.8 p2 | predefined macros cannot be defined or undefined | `define-errors` |
| 6.10.8.2, 6.10.8.3 | environment and feature macros: none defined in 14a (§4) | `predefined` (`__STDC_IEC_559__` stays an identifier) |
| 6.10.9 | `_Pragma`, destringizing, the same refusal as `#pragma` | `pragma`, `pragma-bad`, `pragma-destringize`, `pragma-refused`, `std-6.10.9-pragma` |
| (`-E` output) | separation of tokens, re-readable output, literal values and file names kept | *gen* spacing of long tokens; `paste-avoid`, `bs-eol`, `hash-bol`, `line-name`, `trigraph-splice`, `trigraph-file-name`, every case read back |
| (command line) | `-D`, `-U`, each option its own line | `cmdline`, `cmdline-errors`, `cmdline-backslash`; *gen* usage errors |

No rule of 6.10 is without a case. 6.10.2 p5 (the mapping of header names to files) is
implementation-defined; slopcc uses the name as a path (`include`, `include-bad`).

**`__VA_ARGS__` (C17 6.10.3p5, 2026-12-12).** slopcc has no warnings: like every other
constraint violation of the preprocessor (§4), these are errors, and where GCC accepts
what C17 forbids slopcc reports an error (owners, §1 item 14). GCC 16.2.1 reports
`'__VA_ARGS__' can only appear in the expansion of a C99 variadic macro` as a pedantic
warning: a warning by default, an error with the build's `-Werror` or with
`-pedantic-errors`; the macro is still defined or used.

| Use of `__VA_ARGS__` | slopcc | GCC 16.2.1 | Case |
|---|---|---|---|
| `#define __VA_ARGS__ 1`, `#define __VA_ARGS__(x) x` | error; not defined | warning; defined | `va-args-reserved` |
| `#undef __VA_ARGS__` | error | warning | `va-args-reserved` |
| `-D __VA_ARGS__=1`, `-U __VA_ARGS__` | error at `<command line>` | warning | `va-args-cmdline` |
| a parameter name: `f(__VA_ARGS__)`, `g(x, __VA_ARGS__)` | error ("expected a parameter name", as before) | warning | `define-errors`, `va-args-reserved` |
| `defined __VA_ARGS__`, `defined(__VA_ARGS__)`, `#ifdef`, `#ifndef`, `#if __VA_ARGS__` | error | warning | `va-args-reserved` |
| `#elif __VA_ARGS__` that is evaluated (after `#if 0`) | error | **not diagnosed** (yet the line is evaluated: `#elif 1/0` is an error) | `va-args-reserved` |
| the replacement list of a macro that is not variadic | error (as before) | warning | `define-errors`, `va-args-reserved` |
| ordinary text; a macro argument | error | warning | `va-args-reserved` |
| `#pragma` and `_Pragma` operands, `#include`, `#line` | error (a `#pragma` or `_Pragma` is also refused as a pragma, §1 item 19) | warning | `va-args-pragma`, `va-args-reserved`, `va-args-line` |
| the result of `##` (`__VA_ ## ARGS__`) | error (*the agent's choice, awaiting the owners*: the identifier does not occur in the source text; GCC warns too) | warning | `va-args-reserved` |
| `#error` text | not diagnosed (*the agent's choice, awaiting the owners*: tolerated like other text in `#error`, and the `#error` is an error anyway; the alternative is to refuse it, as C17 6.10.3p5 can be read) | warning (an error with `-Werror` or `-pedantic-errors`) | `va-args-error` |
| skipped groups, an `#elif` that is not evaluated | not diagnosed | not diagnosed | `va-args-skipped` |
| the replacement list of a variadic macro | allowed | allowed | `va-args-skipped`, `variadic` |

### Differential test exceptions

None: on 2026-12-13 all 286 preprocessing runs of the build's compile commands (249
sources, 3,118,027 tokens; this branch after merging `main` at `4ab90c0` through the
14a branch, with the D-121 allocator, the SPAM sandbox code and sloptls) were identical
to `gcc -E` (GCC 16.2.1); the 14a branch alone had 274 runs that day, on 2026-12-12
there were 272 runs here and on 2026-12-06 224; on 2026-12-19, with the thread library
and the `.S` files (D-214) and `main` merged, 335 runs of 294 sources (3,379,627 tokens)
on the 14b branch, 350 of 309 (3,537,556 tokens) on 14c's, 359 of
318 (3,646,072 tokens) on 14d's, 361 of 320 (3,673,490 tokens) on 14e's,
365 of 324 (3,738,400 tokens) on 14f's, 362 of 321
(3,617,768 tokens) on 14g's, 365 of 324 (3,609,530 tokens) on 14h's (376 of 335
with 14d's and 14e's, 388 of 347 with 14g's too) and 393 of 352
(3,894,660 tokens) on 14i's; with 14f and 14g together there were 377 runs of 336 sources
and on `main` with 14h too 392 of 351 (2026-12-20). The literals of
§4 "`-E` output" in which a line splice leaves a trigraph are spelled differently from
`gcc -E` on purpose; no Slopinux source has one. An exception would go into `EXCEPTIONS` in
`tests/slopcc/diff_gcc.py` with its reason and be listed here.

### Mutation check

Deliberate bugs in isolated copies outside the repository made `slopcc-test` fail
(2026-12-06, test VM): letting a macro expand inside its own replacement (hide-set
check removed in `expand_next`: 10 of 172 checks fail) and breaking `##` (the pasted
token keeps only the left operand: 16 of 172 fail). `slopcc-diff` passed with both
mutants: Slopinux's sources do not exercise those rules, so the case suite, not the
differential test, is what guards them.

For the parser (14b, 2026-12-06, test VM), three mutants made `slopcc-parse-test` fail:
a typedef name hidden by an inner declaration still taken as a type (`typedef_name`
looking past the innermost binding: 4 of 216 checks fail, the typedef-scope tree and
the malformed case `typedef-hidden-by-variable`, on both builds); `else` bound to the
outer `if` (2 of 216, `dangling-else`); declarator suffixes applied left to right (4 of
216, `declarators` and `initializers`). `slopcc-parse` passed with the first two (no
source hides a typedef or relies on the dangling `else`) and failed with the third: GCC
disagreed with the type slopcc read in 5 sources.

For assembly source (2026-12-19, copies under `build/`, about 420 checks each): without the
`$` rule 16 checks fail, without `__ASSEMBLER__` 8, without the check of joined tokens 8,
with a writer that separates every pair over 128 bytes 32, and with every file treated as
assembly source 18.

For the code generator (14d, 2026-12-12, x86-64 container), eight mutants each in an
isolated copy in the container's `/tmp` (never committed), with `slopcc-run-test`,
`slopcc-codegen-test` and 1,000 fuzz programs (seed 14, 10 units). Failing checks or
units:

| Mutant | run-test | codegen-test | fuzz |
|---|---|---|---|
| outgoing stack argument area not rounded to 16 (`x86.c`) | 1 | 0 | 0 |
| the case search of a `switch` on an unsigned value compared signed (`lstmt.c`) | 0 | 0 | 1 |
| a call's narrow result not re-extended (`lexpr.c`) | 2 | 0 | 0 |
| an old-style definition's parameter not converted from its promoted type (`cgen.c`) | 2 | 0 | 0 |
| a bit-field store mask one bit short (`lmem.c`) | 2 | 2 | 10 |
| `.quad sym+N` written without its addend (`asmout.c`) | 1 | 0 | 0 |
| `>>` of a signed value emitted as `shr` (`x86.c`) | 3 | 0 | 10 |
| the 7th parameter read 8 bytes off (`x86.c`) | 4 | 0 | 10 |

Each mutant fails at least one suite. The first one at first failed none: Rosetta 2 does
not fault on a misaligned `movaps`, so `abi.c.in` now reads the alignment at five calls
directly (`g_misalign_at*`, written in assembly in `abi.gcc.c.in`). The check also showed
that `slopcc-codegen-test` skipped its IR dump cases (its `check` returned nothing, so
every case looked missing); with that fixed it catches the bit-field mutant through
`ir-memory.ir`.

The independent review of 14d ran 27 more mutants of 14d's files (`slopcc-codegen-test`,
`slopcc-run-test`, the fuzzer and the sources). Two survived every suite and now fail:
`scaled_index` scaling odd element sizes by `size & ~1` (killed by `pointers.c.in`'s
run-time indexes on elements of 3, 5, 6 and 7 bytes) and `main` reaching its end
without returning 0 (killed by `mainend.c.in`, whose `main` ends after a call that
left 7 in `%eax`).

The review's fix round checked its own changes with 14 mutants (2026-12-12, x86-64
container, `slopcc-codegen-test` then `slopcc-run-test`):

| Mutant | Killed by |
|---|---|
| automatic objects: members not looked into (`holds`, `cgen.c`) | codegen-test, refusal `float-automatic-structure-member` |
| automatic objects: arrays not looked into | codegen-test, `float-automatic-array` |
| compound literals not checked (`lmem.c`) | codegen-test, `float-automatic-compound-literal` |
| declared automatic objects not checked (`lstmt.c`) | codegen-test, `float-automatic-object-unused` |
| long lines cut at 511 bytes (`out_vfmt`) | run-test, `longnames` (GNU `as`) |
| memory operands cut at 64 bytes (`mem_text`) | run-test, `longnames` (link) |
| the frame limit only in the writing pass | codegen-test, frame cases |
| the output opened before code generation (`main.c`) | codegen-test, "a refusal leaves an existing output file as it was" |
| an existing file keeps partial output after a write error | codegen-test, write error (`RLIMIT_FSIZE`) |
| an existing file removed after a write error | codegen-test, write error |
| `_Bool` from an address without offset is 0 (`ldata.c`) | codegen-test, `_Bool` address constants |
| no memory check between the passes (`cc_codegen`) | codegen-test, "near the memory limit a run succeeds or writes nothing" (added afterwards: the mutant wrote 2 MiB to a pipe and then failed) |
| the longest name not recorded (`ir_sym`) | **survives** |
| long diagnostics cut at 399 bytes (`cg_error`) | **survives** |

The memory check between the passes first survived: the search for a translation unit
whose first pass fits below the 256 MiB limit and whose second would not had rebuilt
the wrong target, so the mutant was never run. Redone after the merge with `main`, it
found the window (51,000 functions with a block-scope static each: the mutant wrote
2 MiB to a pipe and then failed), and `slopcc-codegen-test` now checks there that a
run either succeeds or writes nothing (slopcc only; it takes about 40 s). The two
survivors are not reached by any test: without the recorded longest name the writing pass grows its buffers as it goes (`out_room`), which only
moves where a memory limit would be reported; and the only code generator diagnostics
that carry a name are internal errors no program reaches.

## 7. Handoff (for 14m and later sub-items)

**14m is implemented, not yet accepted** (2026-12-13, brought up to date 2026-12-20,
branch `stage8-14m-slopcc-selfhost`, stacked on 14l; §19, D-152):
`scripts/slopcc-stage2.mk` builds all four tools; `make slopcc-stage3` builds stage 3
with stage 2's tools through the same driver and makefile; `make slopcc-selfhost` audits
the 16 binaries and runs `scripts/slopcc-build.py compare` (stage 2 = stage 3 byte for
byte at `-O0` and `-O1`: 317 files, 472 commands); `slopcc-libc-stage2` (in `make
check`), `slopcc-stage2-suites` and `slopcc-stage2-opt-suites` (two CI jobs) run the
second half of the row. The 2026-12-17 follow-up to #227 sequences IR emission
explicitly (§19). Check those jobs in CI before accepting 14m. A new slopcc suite of
`make check` goes into `SLOPCC_STAGE2_SUITES` too (`slopcc-stage2-suites-check` fails
otherwise), finds the tools through `SLOPCC_TOOLS` and takes a limit that stage 2 needs
longer from `tests/slopcc/limits.py`. **14n is implemented on its branch**
(§20, D-219). What it started from (the package that bootstraps slopcc):
the stage-2 tree is one driver build whose only inputs are the source directories
`slopcc sloplibc slopinit sloplog scripts` and the four tools, so a package recipe needs
the same sources and `scripts/slopcc-stage2.mk`; `slopcc -c` runs the `slopas` beside
it, so the four tools are installed in one directory.

**14l is done on its branch** (2026-12-13, brought up to date 2026-12-20, branch
`stage8-14l-slopcc-opt`, stacked on 14k; §18, D-151): `-O1` adds constant folding and propagation (`ofold.c`), dead-code
elimination (`odce.c`) and register allocation (`opromote.c`, `ra.c`, `x86reg.c`),
driven by `opt.c`; off by default. `make slopcc-opt-gain` measures criterion 12.6 on
two stage-2 builds (`make slopcc-stage2`) with the instruction counter
(`scripts/count-insns.sh`, `scripts/qemu-insn-count.c`, needs `qemu-x86_64`): 2.990×
fewer instructions, `.text` 63.9% smaller (QEMU 11.1.4; the check enforces the
thresholds). The independent review of `58f766ba` is answered (liveness in postorder,
one fixed `-O` place in the build check, slopas in `slopcc-opt-test`, D-151 choices
15–23). **For 14m** (self-hosting): the stage-2
build already exists (`scripts/slopcc-stage2.mk` through 14i's driver, one tree per
`-O` level); stage 3 is the same makefile run with the stage-2 tools, and the
comparison of stage 2 and stage 3 a byte comparison of the two trees. Whether the
fixed point is taken at `-O0` or `-O1` is for the owners (D-151 choice 1 keeps `-O0`
the default). `SLOPB_OPT=-O1` builds every component at `-O1` in `build/slop-O1`; CI runs
slopsh's suites on it (`slopcc-slopsh-opt-test`). A new IR operation must be listed in
`ir_for_uses` (`opt.c`; the compiler refuses it otherwise) and, if `-O1` may not touch it,
in `tests/slopcc/optkeep.py`; §18 "Atomic and thread-local objects" says what each pass
relies on.

**14j is implemented** (2026-12-13, revised 2026-12-19, branch
`stage8-14j-slopcc-components`, PR #217, merged; §17, D-149): `make slopcc-libc` builds
every C component and the components' C test programs in `build/slop/` through 14i's driver (the
components' rules in `scripts/slopcc-libc.mk`, each program's inputs passed as
`SLOPB_LINK_<name>`), `slopcc-libc-compare` compares them all with the GCC build, and
`make slopcc-components-test` runs every component's host suite on them in
`build/slop-run/` (in a CI job of its own, not in `make check`, D-149 choice 1); five
QEMU suites (`run-test-*-slopcc`) are in `make run-tests`, after every default-build
suite. A new component suite needs a `*-slopcc` target in `SLOPCC_HOST_SUITES`, a new
program an entry in `SLOPB_COMPONENT_PROGRAMS` with its `SLOPB_LINK_<name>`. When
slopcrypto or slopcc's code generation changes, `slopcrypto-test-slopcc` may fail on
`scripts/tests/slopcrypto-branches-slopcc.txt`: review the named function again before
changing its entry (choice 4). **Left out** of the unoptimised build's suites: three slopsh
tests with a 1 MiB stack (open question A; `SLOPSH_SLOPCC_LEFT_OUT` in `slopcc-build/rules.mk`), which
14l runs on the `-O1` build. What CI has shown: run 49096622584 on `96bae894` passed `make
check` (`slopas-diff`, `slopcc-libc`, the slopcc libc-tests, `slopcc-libc-compare`,
`slopcc-libc-repro` with the components) and `make run-tests` with the seven slopcc QEMU
suites, and the maintainer approved PR #217 there. Since then 14i is merged at
`8abbcb82`, and 14j carries the maintainer-review fixes of 14g and 14i: 14g's slopas
refuses a section's name used as a symbol or label and no longer writes unreferenced
undefined `.weak` symbols; 14i's comparison compares initial contents over both sides'
named objects (`b002531d`; on 14j's objects that needed D-149 choice 8's contents rule
for the 9 `FOLDED_GLOBAL` statics); 14i's driver hashes only the source directories and
replays from a copy in `build/slop.src` (`bcda9582`), so `SLOPB_SOURCE_DIRS` names every
directory the components' build reads (choice 10). 14k (below) adds the UBSan
builds to the same build, and makes `slopnet-parser-test` and `resolv-test` the GCC
build's UBSan programs there too. 14l runs slopsh's tests whole on the `-O1` build (§18);
slopcrypto's branch list is for the unoptimised output, so optimised code needs its own
review (choice 4), which nobody has made.

**14i is done and merged** (PR #212;
§15, D-145): `make slopcc-libc` builds sloplibc and libc-test with slopcc, slopas,
sloparc and slopld in `build/slop/` through `scripts/slopcc-build.py`, in an empty
environment whose `PATH` holds `mkdir` and those four tools; every recorded command must
be one of six fixed forms, and a replay of the recorded commands must reproduce every
file, run from a copy of the source directories alone. CI on `c71a9d34` passed its
acceptance (§15). **For 14j** (every other C component and the C test programs): extend the
same build rather than starting another. Add the components' rules to
`scripts/slopcc-libc.mk` (or a sibling makefile run the same way) in the fixed forms:
tools by bare name, plain arguments, no other program, no shell syntax, no
`$(shell ...)`; pass their objects as variables from the main Makefile's
`$(SLOPB_STAMP)` rule, add their sources to `--sources`, their directories (every one
whose files the build reads: sources, headers) to `SLOPB_SOURCE_DIRS`, and their programs and
archives to `--outputs`, and give each program an ELF audit outside, like
`build/.audit-slopb-%`, run after `$(SLOPB_VERIFY)`. Links that need `--wrap=SYMBOL`
write `slopld -static -Map=FILE.map --wrap=SYMBOL... -o FILE INPUTS` (the `slopld` form
takes `--wrap=NAME` there and nowhere else, D-145 choice 4). The replay and the
comparison of the files then cover them without change. New suites of the slopcc
build go after every default-build suite in `run-tests` and `check` (choice 13).

The earlier handoffs follow.


**14e is done** (2026-12-12, merged into `main` on 2026-12-20; §13,
D-143): `float`, `double` and `long double` compile everywhere integers do, floating
constant expressions have GCC's exact values, and floating code links and runs with
GCC-compiled code in both directions. **14d** (integer and pointer code, §10, D-140) is
the layer below. What is still refused, and by which sub-item it is to be added, is §10
"The border" with §13 "The border after 14e" and §14 "The border after 14f". **14f**
(variadic functions, structures by value, the rest of the ABI, `__int128`, the builtins,
`__asm__`; §14, D-144) is done and runs 14e's second acceptance test (libc-test's float,
math and printf-float parts with sloplibc's maths compiled by slopcc, §2;
`slopcc-libc-math`), and so are **14g** (the assembler, §11) and **14h** (the linker and
the archiver, §12).

- **What 14f was given (done, §14; the counts are from before it).** Refusals: `cg_check_func_type()` (`cgen.c`: variadic definitions,
  structures returned or passed by value in a definition), `call()` (`lexpr.c`: calls
  to variadic functions, structure arguments), `lower_struct_value()` (`lmem.c`: a call
  returning a structure), `builtin()` (`lexpr.c`; the floating builtins are 14e's and
  done), the `N_ASM` case of `lower_stmt()` (`lstmt.c`), `cg_ir_type()`,
  `cg_auto_object()` and `make_piece()` (`__int128`). What the sources use
  (`slopcc-codegen-sources`, §10 "Real sources", after 14e): calls to variadic functions
  in 238 of 388 runs (`printf` and the like; the largest group by far), variadic
  definitions in 24, structures returned by value in 26 and passed by value in 29
  (sloplibc's maths returns and passes `double` pairs, `sloplibc/src/xpair.h`), `__int128` arithmetic
  in 3 (one of them, `tests/toolchain/audit/static-libgcc.c`, also has the run counted
  for `__int128` static objects; one refusal per function hides the others, so
  these are lower bounds),
  `__asm__` in 12 (`sloplibc/src/math.c` and every maths file through `xpair.h`'s
  `fsqrt`; `tests/sloplibc/libc-test-mtrans.c`), and the builtins `__builtin_bswap16`,
  `__builtin_bswap32`, `__builtin_clzl` (5 runs), `__builtin_ctzl` and `__builtin_memcpy`
  (4 runs each since `main`'s allocator came in, `sloplibc/src/malloc.c` and
  `malloc-debug.h`), `__builtin_add_overflow`,
  `__builtin_sub_overflow`, `__builtin_mul_overflow`, `__builtin_unreachable` and the
  `__builtin_va_*` family. The thread features added on 2026-12-19 (D-200) that 14d
  left, the six `__atomic_*` builtins, `__builtin_trap`, `__builtin_thread_pointer` and
  `__asm__` outside a function, are done too (§14). The floating parts of 14f:
  - Variadic calls: `%al` already holds the number of vector registers used for a call
    without a prototype (`call()` in `x86.c`; `classify()` counts them); set it the same
    way for a call to a variadic function. Arguments after `...` are already promoted
    (`float` to `double`); a `long double` variadic argument goes on the stack like a
    named one.
  - Variadic definitions: the register save area needs `%xmm0-7` stored besides
    `%rdi`-`%r9` (guarded by `testb %al, %al` as GCC does, or always); `va_arg` of
    `double` reads `fp_offset` (48 to 176), of `long double` the overflow area aligned
    to 16. Every new instruction goes into the contract (§10, §13).
  - Structures by value: the System V classification per eightbyte (INTEGER, SSE,
    X87/X87UP, MEMORY); a structure of two `double`s is SSE+SSE (`%xmm0`, `%xmm1`), one
    with a `long double` is MEMORY (a MEMORY result is returned through a hidden
    pointer in `%rdi`, returned again in `%rax`). `classify()` in `x86.c` does the scalar part; the IR's
    `call` carries vregs only, so structures by value need a memory-argument form. Keep
    the rule that slopcc never calls `memcpy` by itself (D-140 choice 3) or record a new
    decision.
  - `__asm__` with `"=x"`/`"x"` (an SSE register: `sloplibc/src/math.c`'s `sqrtsd`) and
    `"=t"`/`"0"` (the top of the x87 stack: `xpair.h`'s `fsqrt`) constraints, and the
    `"=m"` of `libc-test-mtrans.c`'s `fnstcw`.
- **After 14f.** Nothing of 14f's scope is left; its refusals (§14 "The border after
  14f") have no source behind them. Open for later sub-items: 14k decides whether
  `__builtin_unreachable` traps (D-144 choice 5), 14l can keep structures and `__int128`
  halves in registers (every one goes through memory now) and replace the 128-step
  division loop.
- **For the assembler (14g).** §10 "What slopcc emits", §13 "What slopcc emits:
  the additions of 14e" and §14 "What slopcc emits: the additions of 14f" are together
  the exact contract (§14 also lists the four `__asm__` template lines the sources
  produce and the text of `__asm__` outside a function, the only lines outside the
  format), kept up to date by every code
  generation change (§13 gives the encodings of the x87 register forms, whose AT&T
  operand order is a trap). slopcc's floating compares are `ucomiss`, `ucomisd` and
  `fucomip` only: it emits no SSE compare with a fixed predicate (`cmpltsd`, ...) and no
  `fnstsw`. The run-test corpus (31 programs, among them `float`, `floatabi`, `floatinit`,
  `floatthreads`, `libcfloat`, `threads`, `threadabi` and `atomics`), the IR cases,
  `slopcc-codegen-sources` (every real source compiled since 14f: 392 runs, 2,338,387 lines
  of assembly), `slopcc-codegen-fuzz` (100 translation units of 100 programs, with floating
  code since 14e and structures, variadic calls, `__int128` and the atomic builtins since
  14f), `slopcc-abi-matrix` and
  `slopcc-float-consts` (static floating data) are inputs to compare `slopas` with GNU
  `as` on; `slopas-diff` does so for the run-test corpus in `make check` (§11 "Handoff"). Relocations
  GNU `as` makes from slopcc's text (§10 "What slopcc emits" has the exact rules):
  none for a `%rip` operand or a `call` naming a local symbol of the same section (a
  `static` function referenced from `.text`) and none for a jump; otherwise
  `R_X86_64_PC32` for a `%rip` operand (addend `±N - 4`; against the symbol when it is
  global or undefined, against its section symbol with its offset added when it is
  local), `R_X86_64_PLT32` for `call` of a global or undefined function, and
  `R_X86_64_64` for `.quad` (against the symbol, or the section symbol plus offset for a
  local one). The thread features add
  `R_X86_64_TPOFF32` against the thread-local symbol itself, also a `.Ls` one (§10), and the
  sections `.tdata` and `.tbss`. Branches are
  relaxed by GNU `as` (§10 "Branches"). 14e added no directive and no relocation.
- **14k is implemented on its branch, not accepted** (§16, D-150; it merges 14j): `-fsanitize=undefined,float-cast-overflow
  -fsanitize-trap=all` adds the checks in the lowering (`lcheck.c`); the IR gains the
  `trap` instruction (since D-200 `__builtin_trap`'s too) and the `trapv` flag of `add`, `sub`, `mul` and `neg`, the
  assembler contract `ud2` and `jo .LBn` (§16 "What slopcc emits"). The slopcc build
  makes the UBSan builds of sloplibc and of every C component (`build/slop/obj/ubsan/`,
  the three UBSan archives, 20 UBSan programs; the driver's `-S` form takes
  `UBSAN_FLAGS` directly after `-S`); `make slopcc-components-ubsan-test` runs the
  UBSan host suites on them in `build/slop-ubsan/`, and the CI job `make
  slopcc-components-test` runs them with 14j's (results in §16) and four
  `run-test-*-ubsan-slopcc` suites end `make run-tests`. A pass of 14l that treats
  `trap` as the end of a block must keep D-144 choice 26 or change it there. A new
  UBSan program of the GCC build needs its rule in `scripts/slopcc-libc.mk`, its name
  in `SLOPB_UBSAN_PROGRAMS` and its `SLOPB_LINK_<name>`. For 14l: the checks are ordinary IR (a `brcmp` to
  the function's trap block), so constant folding removes the ones whose operands are
  known to make them hold; keep the trap block the last block, and the size cost of §16
  is the number to improve.
- **For 14l and 14m.** 14l: the IR is not SSA (vregs are assigned in
  two blocks by `&&`, `||` and `?:`), every vreg has a frame home (`x86.c`), and
  `--dump-ir` is the form to show a transformation on; the `ir-*.ir` cases change
  when the IR does; what may not be done to an access with a memory order is in §14
  "Atomic builtins". 14m: the output depends only on the input (no addresses, times or
  hash order; labels are numbered in source order), and slopcc and slopcc-ubsan give
  byte-identical text in every suite. See §19 for the cross-stage regression.
- **Bugs found in earlier sub-items during 14d:** one, in the analysis (14c), found by
  the independent review of 14d: a brace-enclosed initializer for a subobject did not
  override earlier initializers of its members (C17 6.7.9p19), so 14d wrote the wrong
  bytes for such static and automatic objects. It was fixed on the 14c branch
  (`sinit.c`, fourth and fifth 14c rounds), not in 14d's consumers, and merged here
  (`2d3998bf`); `lower_auto_init` now handles the new zero-fill element (`b81fae6c`,
  test first: slopcc crashed on it), `data_object` refuses one as an internal error,
  and `tests/slopcc/run/overrides.c.in` checks nested structures, array rows, union
  member switches, strings into character-array subobjects, bit-fields, brace elision
  and dropped side effects in static and automatic objects against GCC (the slopcc
  build before the merge printed 15 of its lines wrong). Where D-113 keeps the rest of
  an earlier struct value and GCC drops it, the case checks each compiler against its
  own rule (`RUNTEST_SLOPCC`). None
  in the preprocessor or parser. Two behaviours of earlier sub-items met here are by decision, not bugs:
  bit-fields only of `_Bool`, `int`, `signed int` and `unsigned int` (§9), and
  multi-character constants refused (§4).
- **Gaps of earlier sub-items closed in 14e:** 14c gave a cast of a negated floating
  constant to `_Bool` (`static int i = (_Bool)-1e40;`) no value, as it left floating
  values to 14e, so 14d stopped with "internal error: initializer is not a constant the
  code generator knows"; 14e computes it (1; `tests/slopcc/run/float.c.in`, `si`). The
  three limits of §9 "Not done in 14c" that waited for floating values are gone (§13).
- **GCC faults and a Rosetta effect found in 14e** (neither slopcc's bugs; §13 "Tests"):
  GCC 16.2.1 rewrites `0.0 - x` into `-x` even at `-O0` when `x` comes from an integer,
  giving `-0.0` for `x == +0.0` against C17 F.9.2 (confirmed from the assembly), and does
  the same to `0.0 + -x` and its like; the fuzzer runs GCC with `-frounding-math`, which
  stops it; and its `-O2` computes generated floating programs
  unlike its own `-O0`: seed 7 program 303 is a confirmed GCC bug with a 12-line
  reproducer, while seed 14 programs 629 and 4570 differ under Rosetta only and agree
  on native x86_64 with the same GCC 16.2.1, so they are an emulator effect, not a
  confirmed GCC fault. With `-frounding-math` none of the three differs any more, the
  fuzzer's table of known disagreements is empty (D-143 choice 12), and any
  disagreement fails it.
- **A bug of 14e found and fixed in 14e:** a hexadecimal `long double` constant at the
  top of the range whose first hex digit has fewer than four significant bits
  (`0x1.fffffffffffffffep16383L`, the largest value, or `0x1p16383L`) was taken as
  infinite before it was rounded; found by the class-boundary checks added to
  `run/float.c.in` after the mutation check, and covered by `slopcc-float-consts`'s
  extremes since.

- **Where things are:** sections 3-5, 9 and 10; `slopcc/pp.h` (preprocessor),
  `slopcc/cc.h` (parser: types, declarations, tree nodes, builtins, scopes),
  `slopcc/sema.h` (semantic analysis) and `slopcc/ir.h` (IR and code generation, with
  the list of its files) document the interfaces; `cc_parse()` fills `struct parser`'s
  `top` list, `cc_sema()` annotates it; `slopcc/tdump.c` shows how to walk the analysed
  tree (every node kind, `else if` arms in an `N_IF`'s `d` list, a run of labels in the
  first label's `d` chain), `slopcc/dump.c` the plain one, `slopcc/cgen.c` how 14d
  walks it. Decisions: D-095 (scope), D-111 (parser), D-113 (analysis), D-140 (code
  generation).
- **Thread features for 14d to 14h** (D-200, §9): a thread-local object has
  `decl->duration == SD_THREAD`; `_Atomic` is `Q_ATOMIC` in `quals` of the lvalue's type
  (`node->ety` with `node->lv` set: a name, member, subscript, `*`, compound literal or a
  `_Generic` selection of one of them), also when it is read: test it there, because the
  value's type has lost it. (A member of a struct value, `f().m`, has the atomic type
  without `lv`: it is no lvalue.) By C17 6.2.6.1p9 a plain read or `=` of an atomic object
  is sequentially consistent. The `__atomic_*` calls are `N_BUILTIN` nodes with the
  operands in order in `node->a`; the object's type is the first operand's pointee, which
  may be `volatile` (the access is then a volatile one too) or, for a load, `const`; every
  value operand and the result have its unqualified type, and each order (and `weak`, always 0) is a constant,
  `node_value()`. A file-scope `__asm__` is an `N_ASM` item of `top` with only its
  template in `node->b`, to be copied without `%` substitution.
- **What the analysed tree gives the code generator** (`cc_sema()`'s result; never
  run on a tree with errors):
  every expression has its type (`node->ety`, qualified for an lvalue; use the
  unqualified type of a value) and `node->lv`. Implicit conversions are `N_CONV` nodes
  with their reason above the operand, at most one per conversion step: array and
  function decay (`decay`, `function`) is its own node; an operand of a binary operator
  has one `arith` node to the common type, which includes its integer promotion (`c +
  ul` with `char c`: `convert arith: unsigned long` directly above `c`); `promote` is the
  integer promotion alone (unary `-`, `~`, `+`, shift operands, the controlling
  expression of `switch`); `assign` the conversion as if by assignment (assignment,
  initializer, argument through a prototype, `return`); `default-arg` the default
  argument promotions; `null` and `pointer` pointer conversions. The lvalue conversion
  is no node: an lvalue used as a value is loaded. Compound assignments carry their
  computation type in `node->cty`. Integer constant expressions carry their value
  (`node_value()`, 128-bit two's complement) and `cst == CK_INT`; arithmetic constant
  expressions that are not integer ones have `cst == CK_ARITH` (their floating value is
  14e's). Every constant expression of either class carries in `cerr` the first reason
  it is not valid where it is evaluated, passed on by every conversion and operator from
  the operands that are evaluated (§9): `CE_COMMA` (a comma operator, whose value is
  still the one shown), an undefined evaluation (`CE_OVERFLOW`, `CE_DIVZERO`,
  `CE_SHIFT`, `CE_NEGSHIFT`, `CE_FLOAT_RANGE`), or `CE_UNDECIDED` (an operand with one of
  these is evaluated or not depending on a floating condition). `CE_FLOAT_RANGE` marks a
  conversion, by a cast or implicitly (`convert assign`), of a floating constant under
  unary `+` and `-` to an integer type other than `_Bool` whose range does not hold its
  integral part (6.3.1.4p1), and the `convert assign` of such a constant in an
  initializer of a bit-field whose width and signedness do not hold it (6.7.2.1p10:
  `{ 7.0 }` for an `int b : 3`, range -4 to 3; a `_Bool` bit-field has no range). A
  cast of a floating constant itself is an integer constant with its exact value (to
  `_Bool`: 0 for zero, else 1, of any size); every other conversion of a floating
  value to an integer type is `CK_ARITH` with no value, and one of another floating
  expression (`1e300 + 0`) is not range-checked before 14e (§9). Where C17 requires a
  constant expression the analysis has already reported every `cerr` it evaluates. In
  a tree without errors a `cerr` therefore remains in two places: in an expression
  evaluated at run time (an automatic initializer, any expression that is not a
  required constant), and in an operand that is never evaluated, below a node that has
  none: the unselected operand of a `?:` and the skipped operand of `&&` or `||` whose
  condition is an integer constant, and the operands of `sizeof`, `_Alignof` and of
  `_Generic` that are not evaluated (`int g = 1 ? 2 : 1 / 0;` dumps `cond: int = 2`
  with `binary /: int = <undefined>` below it). So: a node with `cst != CK_NONE` and
  no `cerr` has its final value (`node_value()` for `CK_INT`), and every `cerr` below
  it is in an operand that is not evaluated; compile a node with a `cerr` only where it
  is actually evaluated, as ordinary code, never folded (the comma is evaluated; 14k
  traps on the undefined evaluation). `convert null` stands only above a null pointer
  constant converted to a pointer type (6.3.2.3p3: an integer constant expression of
  value 0, or one such cast once to `void *`); one converted to `_Bool` (`_Bool b =
  (void *)0;`) has `convert assign: _Bool` above the cast, as an address constant
  converted to `_Bool` has (value 0 for a null pointer, shown without a value), and a null pointer value such as
  `(void *)(void *)0` is converted by `pointer` or `assign` and is a null pointer all
  the same. Member accesses carry
  `node->off` (offset in the operand's type, anonymous members included) and the member
  `decl` with `bitfield`, `bit` and `bwidth`. Objects carry `linkage`, `duration`,
  `oalign` and `elems`, the flattened initializer. Each element has an offset, a type,
  and either a converted expression or a string for a character array. A `_Bool`
  initialized from an address constant, `_Bool b = &x;`, has an `assign` conversion of
  the address there, value 1, or 0 for a null pointer. **The contract for `elems`
  (changed in the fourth 14c review round, D-113):**
  start from an all-zero object and apply the elements in list order. Each element
  initializes all of its subobject: a scalar, a bit-field (`width` bits at `bit`), a
  struct or union value, or a string. A string element also zeroes the array past its
  terminating NUL; the zero-filled object already holds those zeros unless an
  enclosing value was written first, and then a zero-fill element comes before the
  string. An element with **`expr == NULL`** is a *zero-fill*: it sets the bytes of its
  subobject (`offset`, size of `type`, never a bit-field) to zero. Overridden
  initializers are no longer in the list, so no element is evaluated in vain, and two
  elements overlap only when the earlier one is a struct or union value or a zero-fill
  enclosing the later one, which then overwrites part of it. Zero-fill elements and
  struct or union values occur only in objects of automatic storage duration (and
  compound literals in a function); a static object's elements never overlap. So 14d's
  `lower_auto_init` must handle `expr == NULL` (zero `cg_size(e->type)` bytes at the
  offset; today it would dereference NULL), and `data_object` keeps working as it is.
  The entity
  (`decl->entity`, the first declaration) knows whether it was defined (`has_def`,
  `def`), and `etype` is the type of the object or function: the composite type of all
  its declarations, also of hidden ones. A declaration's own `type` has only what was
  visible where it was declared (6.2.7p4: after `void f(void) { extern int a[3]; }`, a
  file-scope `extern int a[];` has type `int[]`), so emit objects and functions with
  `etype`. Tentative definitions are completed at the end (`etype`). An `extern void v;`
  declaration is valid; `v` is not an lvalue. Compound literals have a `decl` of their own (static at file scope). Each
  function body's `N_BLOCK` has `decl` = `static const char __func__[N]` with its string
  initializer. Struct sizes, alignments and member offsets are `tag->size`,
  `tag->align`, `decl->offset`. Floating constants keep their spelling (`node->text`);
  since 14e a floating constant expression carries its exact value and a `CK_ARITH`
  conversion of one to an integer type its integer value (`node->known`, `slopcc/cc.h`;
  `struct fval`, `slopcc/sema.h`; §13).
- **The three function forms** (`type->proto`: `FN_PROTOTYPE`, `FN_EMPTY` for `()`,
  `FN_OLDSTYLE` for an identifier list; §5, §9): a call through a type without a
  prototype has its arguments already promoted (`convert default-arg`), their number not
  checked; a call through a prototype converts as by assignment (`convert assign`), and
  arguments after `...` are promoted. A function defined without a prototype has its
  parameters in `decl->deftype->params` with their declared types (adjusted: arrays and
  functions to pointers), and its type is marked `type->fndef` (also for `int f()
  {...}`, no parameters); callers pass the promoted types, so the callee converts on
  entry (a `char` parameter arrives as `int`, a `float` one as `double`; `lower_params()` in
  `cgen.c` converts them). `decl->type` of a definition is the composite type (a
  prototype if one was declared, which then checks later calls); use `deftype` for the
  parameters. Compatibility follows C17 6.7.6.3p15 as the text reads (owner): a
  prototype must fit a definition without one (as many parameters, each compatible with
  the promoted parameter; `...` allowed) in redeclarations, conversions, comparisons and
  arguments alike, so a pointer that 14d sees always has a compatible function type.
  Calls to variadic functions and structures by value are 14f.
- **A static assertion as a `for` statement's declaration** (14b review round,
  2026-12-12): the `for`'s `a` operand can be an `N_STATIC_ASSERT`, besides `N_DECL`,
  `N_EXPR` and NULL; it generates no code. It declares no identifier itself, but a tag
  or an enumeration constant inside its expression (`sizeof(struct T { int x; })`)
  would be declared in the `for`'s scope; 14c refuses that under 6.8.5p3, as inside
  every expression of a `for` declaration (the parser records the declaration's
  bindings as the scope's `for_decl`; tags in the other clauses are allowed). 14c
  checks the assertion like any other (`for_stmt` in `slopcc/sstmt.c`, which calls
  `static_assertion()`; its expression is the `N_STATIC_ASSERT`'s `a`), and both dumps
  print it under `init:` (`slopcc/dump.c`, `slopcc/tdump.c`), so a tree without errors
  has only true ones there. Every walker of `N_FOR` must take all four forms (14d's
  `for_stmt()` in `slopcc/lstmt.c` does).
- **Locations are lines only.** Every diagnostic and every node has a file and a line, no
  column; columns would need a change to the lexer and `struct tok`, then to every node.
  (14k's checks print nothing: they trap, D-150.)
- **Open questions and known limits:** the choices awaiting the owners are in §8,
  D-140 (14d's), D-143 (14e's), D-144 (14f's) and D-145 (14i's), none blocks 14j; the answers of
  2026-12-07 are in §1 items 20-29 (C17 6.7.6.3p15 as the text reads for functions
  defined without a prototype, C17 rather than GCC where GCC refuses more, the archiver
  `sloparc`, the approved criteria wording). Limits: §5 and §9 (the parser's nesting and
  counts, 1024 `_Generic` associations, about 200 bytes per token in the 256 MiB
  arena). Decision numbers: the block D-110 to D-139 is no longer reserved for this
  effort; the compiler has D-095, D-111 (the parser) and D-113 (this analysis), and the
  rest went to other work (among them D-122 to D-128 on `main` and D-129 to D-139 for
  SPAM). 14d has D-140, 14e D-143; later sub-items take their numbers from the managing agent.
- **Test inputs:** name C test data `NAME.c.in` (section 6, naming rule); only real
  test programs are `*.c`. Parser cases are in `tests/slopcc/parse/`, analysis cases in
  `tests/slopcc/sema/`; their expected trees were produced by slopcc and then checked by
  hand line by line (the review that matters: a wrong expected tree hides a bug), so
  check a new `.tree` or `.types` the same way. GCC is the one oracle module
  (`tests/slopcc/oracle.py`); extend it rather than adding another.
- **14g, the assembler (§11, D-142), for the code generator and 14i.** `slopas` is
  done and tested against GNU `as` on the assembly of every C source of the build, the
  `.S` files and slopcc's own assembly of the run-test programs, 14f's included; in
  the build only 14i's `build/slop/` (§15) uses it so far. §11
  "Handoff" says what the code generator must keep to and how 14i assembles with it.
- **14h, the linker and the archiver (§12, D-141), for 14g and 14i.** `slopld` and
  `sloparc` are done and tested against GNU ld and GNU ar on every link and archive of
  the build; in the build only 14i's `build/slop/` (§15) uses them so far.
  - **What `slopas` (14g) must produce so that slopld links it** (slopld refuses
    anything else, naming the file and the feature): ELF64, little endian, version 1,
    **OS/ABI 0** with ABI version 0 (GNU `as` writes 3, "GNU", when a source uses
    `gnu_indirect_function` or `gnu_unique_object`; slopas must not), `ET_REL`,
    `EM_X86_64`, flags 0, header and section-header sizes 64, no program headers, no
    extended section numbering (symbols can name sections below 0xff00 only); section 0 all zero, every alignment 0 or a power of two up to
    65,536, every name in `.shstrtab`, every section's contents inside the file.
    Sections: `.text`/`.text.*` PROGBITS with flags exactly alloc+exec; `.rodata*` alloc,
    alloc+merge or alloc+merge+strings; `.data*` exactly alloc+write; `.bss*` NOBITS
    exactly alloc+write; `.tdata*` PROGBITS and `.tbss*` NOBITS exactly alloc+write+tls;
    `.note.GNU-stack` PROGBITS with flags 0 (emit it; any
    flag is refused); `.comment` (not allocated) and
    `.note.gnu.property` (NOTE, alloc) are accepted and dropped, so slopas need not
    write them; one `.symtab` (entry size 24, `sh_link` its `.strtab`, which ends in a
    NUL byte, `sh_info` the first global), `.strtab`, `.shstrtab`; relocations only in
    `SHT_RELA` sections (entry size 24, not allocated, `sh_link` the symbol
    table, `sh_info` the section relocated; at most one per section, none for `.bss`,
    `.tbss` or a dropped section). No `SHT_REL`, groups, `.eh_frame`, `.init_array`,
    debug sections. Symbols: the null symbol first, locals before `sh_info`, globals
    after; local types untyped, object, function, section, file (file symbols
    absolute), never undefined or common; globals `STB_GLOBAL` or `STB_WEAK`, untyped,
    object or function, named; every symbol of `.tdata` or `.tbss`, and every undefined
    symbol that is thread-local, `STT_TLS`; common symbols global with a power-of-two alignment up
    to 65,536 in `st_value`; `st_other` only the visibility bits; a defined symbol's
    value at most its section's size. Relocations: the seven types of §12 (thread-local ones against the `STT_TLS` symbol
    itself, never a section symbol), field inside
    its section, symbol index valid and not 0; references to local labels through
    section symbols (as GNU `as` writes them) are fine. GNU `as` output already meets
    all this (the survey); `slopld-diff` linking slopas-built objects is a ready check.
  - **What 14i changes to build with them:** the link rules become `$(SLOPLD) -static
    -Map=$@.map [--wrap=SYMBOL ...] -o $@ INPUTS` with the inputs in today's order
    (`start.o`, the objects, `libslopcrypto.a`, `libsloplibc.a`); GCC's driver options
    (`-no-pie`, `-nostdlib`, `-nostartfiles`, `-nodefaultlibs`, `-Wl,`) are dropped,
    since slopld refuses them. The archive rules become `$(SLOPARC) rcs $@ OBJECTS`;
    they already remove the archive first, which sloparc requires. The ELF audit reads
    slopld's map as it is; `slopld` and `sloparc` must be built (with GCC) before
    anything they link. `slopld-diff` stays useful as the comparison with GNU ld.
    Under Rosetta, slopld's outputs run where GNU ld's `.bss`-only layout does not
    (`slophello`).
- **Build and test on the owner's Mac:** build and run in the x86-64
  `slopinux-dev:latest` container (the `:issues` tag no longer exists): `docker run --rm
  --platform linux/amd64 --user 1000:1000 -v "$PWD":"$PWD" -w "$PWD" slopinux-dev:latest
  sh -c 'make -j6 slopcc && make slopcc-sema-test'` (a worktree also needs the main
  repository's `.git` mounted at its own path; name a single file target by its absolute
  path, as the Makefile's `BUILD` is absolute). Run the slopcc suites there one at a
  time (14d's and 14e's: `slopcc-run-test`, `slopcc-codegen-test`, `slopcc-codegen-fuzz`,
  `slopcc-codegen-sources`, `slopcc-float-consts`; after any change to the analysis also
  `slopcc-sema-test`, `slopcc-sema-diff` and `slopcc-sema-fuzz`, whose GCC check matches
  diagnostics by their text; the run tests' programs are ordinary x86-64 programs that
  print and exit, which the container runs; Rosetta refuses to load one whose writable
  segment has no bytes in the file, "bss_size overflow", so `tests/slopcc/run/runtest.h`
  keeps an initialized `volatile` object that every program uses): the container's x86-64 emulation runs `slopcc`, `slopcc-ubsan` and the fuzz
  drivers, and has `gcc`, `make`, `objcopy` and `readelf`, which `slopcc-diff`,
  `slopcc-parse`, `slopcc-sema` and `slopcc-sema-diff` need. Earlier sessions used the
  x86-64 test VM (QEMU TCG in the container, the repository over 9p;
  docs/DEPENDENCIES.md D-070 and the `experiments/rust-rewrite` branch's
  `scripts/dev-container/vm-run.sh`), which gave the same results and stays the fallback
  if a binary stops with SIGTRAP (exit 133) under Rosetta; the guest copies the tree
  without `build/obj` and `build/lib`, so restore them (tar, mtimes kept) if the command
  runs `make`. The fuzz drivers need their work directories (see the Makefile targets).
  Times of every slopcc suite are in STATUS.md. Do not run `make check` or `make
  run-tests` locally; CI runs them on every pull request.

## 8. Open questions

**Choices awaiting the owners (review rounds of 2026-12-12).** Each is implemented in its
most conservative reading and recorded with its alternatives; none blocks 14j:

- 14g (D-142, 41 numbered choices with alternatives; 12-23 added by the review round
  of 2026-12-12, 24 and 25 on 2026-12-13, 26-34, the thread features, and 35-41, the reviews
  of these, on 2026-12-19): `.cfi_*` and debug directives and sections refused (no `.eh_frame`,
  no DWARF); `-o` required, one input file, standard input not read; values that do
  not fit their field are errors, `.fill` values included (GNU `as` warns and
  truncates); a symbol defined twice and an undefined `.L` symbol are errors; numeric
  labels 0-99; `R_X86_64_8`/`16`, alignments up to 2^28, sections outside slopld's
  whitelist, symbols outside their section and relocations in sections slopld drops
  are written although slopld refuses them; `.note.gnu.property` always written;
  string tables without suffix merging; (new) `-o` naming the input refused; a failed
  run leaves an existing output file as it was (GNU removes it); new objects 0666 less
  the umask; `>>` logical; no `$` in names, lower case only; diagnostics escaped and
  cut at 1,024 bytes as slopld's; section names GNU treats specially accepted only with
  the attributes GNU keeps; unsigned shift counts; octal escapes with 8 or 9 refused;
  fifteen more refusals where GNU accepts; the limit values; which line an error
  after the last line names; (new) `fnstsw` only with a memory operand or `%ax`;
  (thread features, 2026-12-19) `%fs:` as the only segment override, not with `%rip`,
  `lea` or a symbol without `@tpoff`; `lock` only in the same statement as one of 17
  instructions with a memory destination; `@tpoff`, `@gottpoff` and `@dtpoff` only where
  the sources use them; symbol and operator must agree; `.tdata` and `.tbss` only with
  their flags written out; `.pushsection` without subsections; the suffix `L` only;
  (its review) `_GLOBAL_OFFSET_TABLE_` not defined by the file and not named where GNU `as`
  writes `GOTPC` relocations; constants used before their value, where GNU `as` writes
  relocations; `.size`, `.weak` and other types on common symbols; a second, different
  visibility; `#NO_APP` as the first line; (the maintainer's review of 2026-12-19) an
  assignment to `.`.
  Decided by the owners on 2026-12-13: no line limit (lines of any length within the
  64 MiB input, choice 22); 32-bit address registers stay refused by slopas, and slopcc
  refuses them in `__asm__`.

- 14h (D-141, 43 numbered choices with alternatives; 23 to 35 added in the fix round
  after the independent review, 36 to 42 with thread-local storage, 2026-12-19: exactly
  two relocation types, `mov` and `add` rewritten as GNU ld does, the section rules, the
  segment's place, strict `STT_TLS`, the ignored `_GLOBAL_OFFSET_TABLE_`, a segment for
  empty sections; 43 after the maintainer's review: the entry point inside the
  executable segment): two separate binaries in
  `slopcc/`; the fixed three-segment layout at 0x400000 with a page per segment and a
  `.bss`-only segment whose offset may lie past the end of the file; mergeable sections
  not merged, no garbage collection, `.comment` and the property note dropped, debug
  sections refused; an executable-stack note refused, a missing note accepted; an
  undefined weak reference is an error; GNU ld's archive rule without `--start-group`,
  an archive needs an index; exactly the options `-static`, `-Map`, `--wrap`, `-o`
  (required); entry `_start` in `.text`; no linker-defined symbols; hidden symbols
  made local; the output symbol table's contents; the section whitelist; the limits;
  relocation values modulo 2^64; control bytes escaped in diagnostics but not in the
  map; output files written only after success; `sloparc` only creates (`rcs`) and is
  deterministic. Added: `--wrap` twice is an error; no empty archive; output and map
  may not be an input or each other (new behaviour); `STT_COMMON` and weak commons
  refused; an empty `.text` refused; a stack note with any flag refused; a hidden
  global keeps its definition's visibility bits; sloparc refuses unknown bindings (new
  behaviour); names starting with `-` are options; a definition replacing a common
  symbol keeps its own size and type (GNU ld keeps the common's for a size-0
  definition); empty output sections with a symbol get a header; the rescans' memory;
  no warnings. Item 10 (now GNU ld's observed rule for common symbols too), 20 (usage
  messages escaped, long diagnostics cut with a mark) and 21 (non-atomic writes; the
  temporary-name-and-rename alternative) changed.

- 14a (D-095): the `-E` spelling `\?` of a `?` that a line splice leaves before a
  trigraph character in a literal (GCC writes it unchanged); a `##` result spelling
  `__VA_ARGS__` is an error; `__VA_ARGS__` in `#error` text is not diagnosed (GCC
  does).
- 14b (D-111): a static assertion as a `for` statement's declaration is kept as the
  `for`'s `N_STATIC_ASSERT` operand.
- 14c (D-113): two of its choices were overtaken by 14e, which computes floating values
  (§13): a required constant expression whose erroneous operand a floating condition
  may skip is decided by the condition (`static int u = 0.0 && 1 / 0;` is valid, as in
  GCC), and a floating expression converted to an integer type is range-checked (`static
  int i = 1e300 + 0;` is an error, as in GCC). Still open: a conditional
  operator in an address constant is refused (`static int *p = 1 ? a : 0;`, 6.6p9 does
  not list `?:`; GCC accepts it); and the question whether a generic selection whose
  result is a null pointer constant is one (`f == _Generic(1, int: (void *)0)` with a
  function `f`: slopcc refuses, GCC accepts).
- 14d (D-140): twenty-five choices of the code generator — the driver options (`-o -`
  a file, the output opened at its first byte, what a write error leaves), the output
  equal to the input refused, structure copy without `memcpy`, `%al` set to 0 for
  calls without a prototype, small arguments and return values extended to 32 bits,
  inline definitions not emitted, alignment above 16 refused, no
  `.size` and no alignment directive for functions, string literals not merged, the
  limits, a partial overwrite of an address constant refused; and, found by the
  independent review (items 13-22): the order of evaluation, tentative definitions
  without COMMON, every `static` function emitted, bit-field access widths, volatile
  accesses, sections, `.L` names, zeroing before initializers, `__func__` only where
  used, and automatic floating and `__int128` objects refused while pointers to those
  types are compiled. D-140 lists each with its alternatives. Four more came with the
  thread features on 2026-12-19 (items 24-27; the local-exec model of item 23 is the
  owners' decision): sections and names of thread-local objects, `xchg` for a store to an atomic
  object, no atomic store for an initializer, and structures with atomic members copied
  as bytes.
- 14e (D-143): thirteen choices — floating constants and constant expressions out of range
  accepted as infinities (`1e400`, `1e39f`; the owners' open point: C17 6.4.4p2 asks
  for a representable value, GCC only warns), NaNs folded as GCC folds them, a NaN
  payload refused, quiet comparisons, `signbit` giving 0 or 1, the x87 rounding mode
  switched around a `long double` to integer conversion, only the 64-bit conversion
  forms, `%al` = the number of SSE registers for calls without a prototype, floating
  constants as immediates, `long double` loads and stores through the x87, an evaluated
  out-of-range floating conversion an error in every required constant expression, and
  the code generation fuzzer passing a GCC `-O2` disagreement only for a program in its
  table of known ones (now empty), and only when GCC `-O0` with the undefined-behaviour sanitizer
  agrees with slopcc, and that fuzzer's GCC running with `-frounding-math`.
- 14f (D-144): twenty-eight choices, listed there with their alternatives. The last six
  came with the thread features on 2026-12-19 (items 23-28): where the text of an `__asm__`
  outside a function goes, the result of a compare-exchange taken from the value found,
  `lock xadd` also when the result is unused, code after `__builtin_trap`, a thread-local
  `m` operand written `%fs:x@tpoff`, and the same code for every memory order.

**No other question is open.** The owner's answers of 2026-12-07 settled the three questions of the 14c
review (§1 items 20-22) and approved every proposal the agents had made to make the
criteria testable (§1 items 23-29: the archiver's name `sloparc`, criteria 12.1, 12.4,
12.5 and 12.6, the feature macros, the order and tests of the sub-items). The
differences from GCC 16 that these answers make are listed in §9 ("Where slopcc and
GCC differ by the owner's decision") and pinned by `tests/slopcc/sema/gcc-differences.cases`.

**The question 14c asked earlier is withdrawn.** It said that `slopinit/service.c` lines
752-753 pass `char (*)[64]` for a `const char (*)[64]` parameter, which C17 forbids and
C23 (N2607) allows. That was a slopcc bug: the argument is `a->after` with `a` a
`const struct service *`, so the member's elements are `const char` (C17 6.5.2.3p3 and
6.7.3p10) and the call is valid C17 (GCC accepts it with `-std=c17 -pedantic-errors`).
slopcc now gives a member of array type of a qualified struct qualified elements, the
source is analysed without diagnostics, `sema/functions` covers it and `sema/wrong.cases`
keeps the real C17 violation (`char x[3][64]` passed for the same parameter).

Behaviour of 14a compared with GCC on the two questions of the review (`__LINE__` in a
macro invocation spanning several lines; macro arguments continuing past the end of an
included file): slopcc and GCC 16.2.1 agree on every input tried (cases
`line-multiline`, `args-include-end`, `name-include-end`), so nothing is open there.
Where slopcc is stricter than GCC (§4: `$`, universal character names, a backslash
at the end of a file, a form feed in a directive, …), the owner's strictness answer
(§1 item 14) applies.

## 9. Semantic analysis (14c)

```
slopcc -fsyntax-only [-I dir] [-D name[=value]] [-U name] file.c
slopcc --dump-types [-I dir] [-D name[=value]] [-U name] [-o out] file.c
```

Preprocesses, parses and analyses the translation unit. `-fsyntax-only` writes nothing
(exit status 0, or 1 with diagnostics); `--dump-types` writes the analysed tree as text
(`slopcc/tdump.c` documents the format: every expression a line with its type, lvalue
flag and constant value, implicit conversions as `convert REASON` lines, struct layouts,
flattened initializers, linkage and storage duration of every object). `-o` with
`-fsyntax-only` is a usage error, and so is a `.S` input file in both modes (D-214).
Errors are `FILE:LINE: error: MESSAGE` lines and exit
status 1, with no output; analysis continues after an error (an erroneous expression has
the error type, so it causes no further reports) up to the 20-error limit. A parse error
stops before analysis. Design: D-113.

### What is analysed

- **Expressions (C17 6.3, 6.5):** the type of every expression; lvalues and modifiable
  lvalues; integer promotions (bit-fields by their width), the usual arithmetic
  conversions (`__int128` ranks above `long long`), array and function decay, pointer
  arithmetic and differences (`ptrdiff_t` is `long`), comparisons, null pointer
  constants (6.3.2.3p3: an integer constant expression with the value 0, or such an
  expression cast once to `void *`; `(void *const)0` is one, as a cast's type is
  unqualified, 6.5.4p5; `(void *)(void *)0`, `(char *)0`, `(void *)(char *)0` and
  `(const void *)0` are null pointers but no null pointer constants, so they are no
  operand for a function pointer in `==`, `!=`, `?:`, assignment, initialization, an
  argument or `return`, and `c ? ip : (void *)(void *)0` has type `void *`, 6.5.15p6;
  a generic selection is a null pointer constant only as an integer constant
  expression of value 0, `_Generic(1, int: 0)`, not when its result is a cast to `void
  *`: `void (*fp)(void) = _Generic(1, int: (void *)0);` is refused, which GCC accepts;
  6.5.1.1p3 gives a generic selection the type and value of its result, not this
  property; an open owners' question, D-113),
  the conditional operator's type (composite pointer types, qualifiers of
  both operands), conversions as if by assignment for assignment, initialization,
  arguments and `return` (6.5.16.1 constraints: incompatible pointers and discarded
  qualifiers are errors), default argument promotions after `...` and for every
  argument of a call without a prototype, casts (6.5.4
  constraints), `sizeof` and `_Alignof` (`size_t` is `unsigned long`), compound literals,
  `_Generic` (the controlling expression after lvalue conversion; unique compatible
  associations), compound assignments with their computation type. The operand of each
  conversion keeps its own type (`N_CONV` above it).
- **Constant expressions (6.6):** integer constant expressions with their exact values
  in their type, from 8 to 128 bits (`slopcc/cint.c`); arithmetic constant expressions;
  address constants in static initializers. Required where C requires them (array sizes,
  bit-field widths, enumerators, case labels, `_Static_assert`, `_Alignas`, `aligned`,
  `format` indexes, array designators, `offsetof` indexes, initializers of objects with
  static or thread storage duration). Where a constant expression is required, an
  evaluated signed overflow, division by zero, shift by a negative count or by the
  width or more, left shift of a negative value, floating constant converted out of the
  integer type's range (6.6p4, 6.5p5, 6.3.1.4p1: by a cast or implicitly, also under
  unary `+` and `-`; `static int i = 1e300;`, `static unsigned u = -1.0;`, `static long l
  = 0x1p63;`, `{ 1, 1e300 }` for an `int[2]`) or comma operator (6.6p3) is an error, whatever the
  constant class of the whole expression: the error of an evaluated operand is passed on
  by every conversion, cast and operator (`static double x = 1 / 0;`, `static double y =
  1.0 + 1 / 0;`, `static int c = 1.0 < 1 / 0;`, `static int *p = &a[1 / 0];`, the
  middle element of an aggregate initializer, an enumerator `-(1 / 0)` are all errors).
  An operand that is not evaluated passes on nothing: the unselected operand of `?:`
  and the right operand of `&&` and `||` when the left one decides (6.5.15p4, 6.5.13p4,
  6.5.14p4; `int a[1 ? 2 : (3, 4)];`, `static double d = 1 ? 1.0 : 1 / 0;` and `static
  double e = 1 ? 2.0 : (0, 3.0);` are valid, `int b[(3, 4)];` is not). A floating deciding
  condition decides the same way since 14e computes it (§13: `static int u = 0.0 && 1 /
  0;` is valid; 14c refused it as not supported yet). Where no constant expression is required (an
  automatic initializer, every other expression) none of this is an error: the
  expression is evaluated at run time (an undefined evaluation traps under 14k), and
  `--dump-types` shows it as `= <undefined>`, `constant <undefined>`, `constant (comma:
  ...)` or `constant <maybe undefined>`. A floating constant may be the operand of a cast to an
  integer type (6.6p6); it is converted exactly (`slopcc/sfloat.c`, D-113). Converted
  implicitly, it is an arithmetic constant whose range is checked the same way (exact
  boundaries: `2147483647.9` and `-2147483648.9` fit `int`, `0x1p63` does not fit `long`
  but `-0x1p63` does, `-0.9` fits `unsigned`), and in an initializer of a bit-field
  against the bit-field's width and signedness (6.7.2.1p10: `static struct { int b :
  3; } s = { 7.0 };` and `{ 2.0 }` for an `unsigned b : 1` are errors, `3.9` and
  `-4.9` fit `int b : 3`; a plain `int` bit-field is signed). A conversion to `_Bool`
  has no range (6.3.1.2): implicitly it is an arithmetic constant (`static _Bool b =
  1e300;` and a `_Bool` bit-field initialized with `1e300` are valid), and a cast of a
  floating constant to `_Bool` is the integer constant 0 for zero and 1 for any other
  value, however large (`(_Bool)1e300`, `(_Bool)0x1p200`) or small (`(_Bool)0x1p-1074`
  is 1; `(_Bool)1e-400`, a constant that rounds to zero in its type, is 0 since 14e). Any
  other floating expression converted to an integer type (`1e300 + 0`, `(double)1e300`,
  `1 ? 1e300 : 0`) is range-checked the same way since 14e computes its value (§13; 14c
  accepted them unchecked, D-113; GCC rejects them too). An address
  constant converted as if by assignment to `_Bool` (`_Bool b = &x;`) is a valid static
  initializer; a cast of one (`(_Bool)&x`) is not a constant expression (6.6p8).
- **Layout (x86-64 System V ABI 3.1.2, GCC for what the ABI leaves open):** sizes and
  alignments of every type (`long double` and `__int128` 16 and 16, `_Bool` 1, pointers
  8, enums 4), struct and union member offsets, bit-fields (next free bit unless that
  crosses a boundary of the type's alignment; unnamed ones do not raise the struct's
  alignment; zero-width ones move to the next boundary), flexible array members,
  anonymous structs and unions, `_Alignas`, `__attribute__((packed))` on a struct or
  union (members at alignment 1, bit-fields packed at bit granularity) or a member,
  `__attribute__((aligned(N)))` on a struct, union, member or object. Enums are
  `unsigned int` unless an enumerator is negative, then `int` (GCC's choice; enumeration
  constants are `int`). Objects are at most 2^63 - 1 bytes.
- **Declarations (6.2.2, 6.2.7, 6.7, 6.9):** storage classes and their placement,
  linkage, storage duration, redeclarations (every declaration of an object or function
  compatible with all earlier ones, also hidden ones, 6.2.7p2; a declaration's own type
  is the composite only with a visible earlier declaration, 6.2.7p4, so `void f(void) {
  extern int a[3]; } extern int a[];` leaves the second `a` incomplete; internal and
  external linkage not mixed; `_Thread_local` on every declaration or none, 6.7.1p3;
  one definition; typedef redefinition only with the same type, 6.7p3, not an enum for
  its integer type or `int (int)` for `int ()`; `enum E` not inside its own enumerator
  list, where the type is still incomplete, 6.7.2.3p3), tentative definitions (an array of
  unknown size gets one element at the end of the translation unit, with the type as of
  the latest file-scope declaration, as GCC; completed incompatibly with a hidden
  declaration is an error), an internal-linkage identifier used but never defined,
  `inline` definitions with external linkage (6.7.4p3: a modifiable static object or a
  reference to an internal identifier, also in `sizeof`, is reported at the end of the
  translation unit, only if no later file-scope declaration without `inline` or with
  `extern` made the definition external, 6.7.4p7), `_Noreturn` and `inline` only on
  functions and not on `main` (6.7.4p4), `_Thread_local`, `_Alignas` (never weaker than
  the type's alignment, equal on every declaration that has one), completeness, `void`
  objects (`extern void v;` is a valid declaration; `v` is not an lvalue), parameters of
  a definition (named, complete), return types, empty declarations.
- **Function declarator forms (6.5.2.2, 6.7.6.3p15, 6.9.1; owner, 2026-12-06: `()`
  declarations and old-style definitions are accepted fully; D-113):** a call through a
  type without a prototype promotes every argument and does not check their number; a
  prototype and a `()` type are compatible when the prototype has no `...` and its
  parameter types are unchanged by the default argument promotions; a prototype that
  redeclares a function defined without one must have as many parameters, each
  compatible with the promoted type of the definition's (`int f(); int f(int a) {...}`
  and `int f(int); int f(c) char c; {...}` are valid, `int f(char); int f(c) char c;
  {...}` and `int f(int); int f() {...}` are not); the composite type of a prototype
  and a type without one is the prototype, so calls after it are checked against it.
  An old-style definition's parameters have their declared types, adjusted (arrays and
  functions to pointers); the body sees them (`decl->deftype`).
- **Qualified array types (6.7.3p10):** the qualifiers of an array type are its
  element type's: `const A x` for `typedef int A[2]` is an array of `const int` (shown as
  written, `const A`), and a member of array type of a const struct has const elements.
- **Initializers (6.7.9):** designators (`.member` also into anonymous members, `[i]`
  within bounds), brace elision, braces around a scalar (one level), excess elements,
  strings for character arrays (plain and `u8` for `char` types, `L` for `wchar_t` =
  `int`, `u` for `char16_t` = `unsigned short`, `U` for `char32_t` = `unsigned int`; too
  long is an error, exactly the length without the NUL is allowed), unions (first named
  member), arrays of unknown size, struct initialization from an expression, constant
  initializers for static and thread objects. A flexible array member takes no
  initializer. Overriding (6.7.9p19-21): an initializer for a subobject drops every
  earlier element inside it (a braced list or string zeroes what it does not list:
  `{ .in.y = 2, .in = { 7 } }` gives `in` 7, 0, 0); selecting another member of a union
  drops what the old member initialized, also bytes the new member does not cover
  (`{ .s.a = 1, .t.y = 2 }` leaves only `t.y`); a later scalar keeps its siblings; brace
  elision initializes members one by one (`{ .in.y = 2, .in = 7 }` keeps `y`);
  bit-fields in one byte are separate subobjects. An overridden initializer is dropped
  and never evaluated (D-113, the agent's choice; GCC does not evaluate it either). An
  earlier struct or union value stays under a later designator into it (see "Where
  slopcc and GCC give different values"). A braced list or string inside such a value
  zeroes its subobject with a zero-fill element.
- **Statements (6.8):** scalar conditions, integer `switch` with promoted controlling
  expression and case values converted to it (duplicates found by sorting), one
  `default`, `case`/`default`/`break`/`continue` placement, labels unique per function
  and every `goto` target defined, `return` with and without a value, `for` declarations
  only of `auto`/`register` objects and of no tag or enumeration constant (6.8.5p3:
  `for (struct S *p = 0; ...)` declares the tag `S` there, a tag or enumeration constant
  being an identifier, 6.2.1p1; a struct without a tag or a tag declared before
  declares none; so does a tag or enumeration constant inside an expression of the
  declaration, `for (int i = sizeof(struct U { int a; }); ;)` and `sizeof(enum { Q
  })`; tags in an expression as the first clause, in the other two clauses or in a
  prototype's parameters are allowed, 6.8.5p3 covers only the declaration), a static
  assertion as a `for` statement's declaration checked like any other (`for
  (_Static_assert(0, "false"); ;)` is an error) and under the same rule (`for
  (_Static_assert(sizeof(struct T { int x; }) == 4, ""); ;)` is an error), `__asm__` outputs (modifiable lvalues, `=`/`+`
  constraints) and memory inputs.
- **Thread features (D-200):** *`_Thread_local`*: on objects only (not in a typedef, on a
  function or parameter; 6.7.1p2-4), at block scope with `static` or `extern`, on every
  declaration of the object or none; `decl->duration` is `SD_THREAD`. Its initializer must
  be constant, and its address is no address constant (6.6p9: static storage duration
  only), so `static int *p = &t;` is an error. *`_Atomic`*: not on an array or function
  type (6.7.3p3) nor on a bit-field (6.7.2.1p5 leaves that to the implementation; GCC
  refuses it too); an atomic type is no qualified version of the plain one (6.2.5p27), so
  `_Atomic int *` and `int *` are incompatible in assignment, comparison, `?:` and
  redeclaration, while both convert to and from `void *` without losing a qualifier; a
  string literal does not initialize an array of atomic characters (6.7.9p14). The value
  of an atomic lvalue has the plain type (6.3.2.1p2): the node keeps the atomic type, no
  `N_CONV` marks the read. Accepted are objects, members, array elements, pointees and
  compound literals of integer and enum types of at most 8 bytes, read, assigned with `=`,
  initialized and addressed, and casts to such a type, whose value has the plain type.
  *`__atomic_*`*: typed by the first argument, a pointer to an object of an integer type of at
  most 8 bytes other than `_Bool` and enum or, except for `__atomic_add_fetch` and
  `__atomic_sub_fetch`, of pointer type; the object may be `volatile` and, for
  `__atomic_load_n`, `const`, but not `_Atomic` or `restrict`. Values are converted to the
  object's unqualified type as if by assignment, the expected value is a pointer to that
  unqualified type, also for a `volatile` object, `weak` is the constant 0; the result has
  the object's unqualified type (`__atomic_store_n`: `void`,
  `__atomic_compare_exchange_n`: `_Bool`). Memory orders are integer constant expressions:
  `RELAXED` and `ACQUIRE` for a load and for the failure order, which is not stronger than
  the success order, `RELAXED` and `RELEASE` for a store, these and `ACQ_REL` for the
  others. `CONSUME` and `SEQ_CST` are "not supported yet" where GCC's documentation allows
  them (`SEQ_CST` everywhere, `CONSUME` except for a store) and an invalid order
  elsewhere. *`__builtin_thread_pointer`* is `void *`, *`__builtin_trap`* `void`; a
  file-scope `__asm__` template is a plain string literal.
- **GCC constructs (owner, §1 item 10):** where each attribute applies (`noreturn`,
  `noinline` and `format` on functions; `format(printf|scanf|strftime|strfmon, N, M)`
  with a character-pointer format parameter and `M` 0 or the position of `...`;
  `packed` on structs, unions and members; `aligned` on structs, unions, members and
  objects; `fallthrough` only on a null statement); the builtins' types and constraints
  (`va_start` only in a variadic function with its last named parameter, `va_arg` not
  of a type the default argument promotions change, `offsetof` of a complete struct or
  union and no bit-field, the classification builtins only for real floating arguments,
  the `*_overflow` builtins with a pointer to a non-const integer other than `_Bool` and
  enum, the `clz`, `ctz` and `bswap` families with an integer argument converted to
  their parameter type, `__builtin_memcpy` with its arguments converted as for
  `memcpy`'s prototype `void *(void *, const void *, size_t)`; `__builtin_huge_val*`,
  `__builtin_inf*` and `__builtin_nan*("")` are arithmetic constants, C17 7.12 needs
  `INFINITY` and `NAN` to be; every other builtin call is no constant expression).
  A builtin without semantics in `slopcc/sbuiltin.c` is an internal error, never an
  error type without a diagnostic.

### Stricter than GCC

Where GCC (16.2.1, `-std=c17`) accepts something C17 does not require and no source
needs it, slopcc reports an error (owner, §1 item 14). The cases in
`tests/slopcc/sema/constraints.cases` show each; among them: `1 << 31` and other signed
shifts into or past the sign bit in a constant expression (6.5.7p4), also inside an
arithmetic constant expression (`static double w = 1.0 + (1 << 31);`); `(int)-1.5`,
`(int)(double)1` and a `const int` object as integer constant expressions (6.6p6, only
a floating constant may be a cast's immediate operand); bit-fields of a type other than
`_Bool`, `int`, `signed int` and `unsigned int` (6.7.2.1p5; GCC allows any integer
type); a struct with a flexible array member inside a struct or array (6.7.2.1p3); a
struct with no named members; ordered comparison of a pointer with 0 and pointer
arithmetic on `void *` or function pointers; `sizeof(void)` and `_Alignof` of an
incomplete array; braces around a braced scalar initializer (`{{1}}`);
`__builtin_clz*` and `__builtin_ctz*` of a constant in a constant expression
(`_Static_assert(__builtin_ctz(8) == 3, "")`, `static int a = __builtin_ctzl(16);`;
GCC folds them); `va_arg` of a
promoted type and `va_start` with another argument than the last parameter (undefined
behaviour, GCC warns); a static initializer like `(long)&x`; an enumerator value outside
`int`; a declaration that declares nothing; an evaluated shift by the
width or more (6.5.7p3) under a unary `+`, `-` or `~` in a static initializer (`int v =
(+((int)-1 << 127));`, which GCC folds with a warning, though it refuses `int v = 1 << 127;`;
the agent's choice, awaiting the owners, D-113); an evaluated integer overflow in the
condition of `?:` (6.5p5; `enum { A = (2147483647 + 1) ? 1 : 2 };`, which GCC folds with a
warning, though it refuses `(2147483647 + 1) != 0`; the agent's choice, awaiting the
owners, D-113); static initializers that are no constant
expression by 6.6p6-8 although GCC folds them (`(_Bool)&x`, `1 || x` with an object
`x`; 6.6p10 lets an implementation accept more, slopcc does not); a floating constant
converted out of the integer type's range where a constant expression is evaluated
(6.6p4) in the places GCC accepts it: where the converted value is only compared or
tested (`static int i = (char)1e3 ? 1 : 2;`, `!(char)1e3`, `(char)1e3 == 0`, `(_Bool)(char)1e3`;
GCC folds them with no diagnostic) and in an array size at block scope (`int
a[(char)1e3 + 200];` in a function, a variable length array for GCC). GCC rejects it,
as slopcc does, where the value is used (`static int i = 1e300;`, `(char)1e3 + 1`) and
in the integer constant expressions at file scope; a conditional operator in an
address constant (`int a[2]; static int *p = 1 ? a : 0;`, also `0 ? &x : &y`): 6.6p9 lists
`&`, `*`, `[]`, `.`, `->`, casts and adding or subtracting an integer constant, not `?:`,
so slopcc refuses it, while GCC folds it (the agent's choice, awaiting the owners, D-113;
pinned by the constraint case `conditional-of-address-constants-in-static-initializer`).
By the agent's choice, awaiting the owners (D-200): the arguments of the `__atomic_*`
builtins, where GCC 16.2.1 also takes `_Atomic`, `_Bool`, enum and `__int128` objects, an
`_Atomic` expected value, pointers to add to or subtract from, and a value or
expected pointer converted between pointer types or between a pointer and an integer, and
at most warns about a memory order that is not constant or not valid for the operation;
and a string literal for an array of atomic characters inside another array or a struct
(`_Atomic char s[2][4] = { "abc", "def" };`), which GCC takes although it refuses `_Atomic
char s[4] = "abc";` (6.7.9p14 covers neither). `sema/wrong.cases` holds 235
single-violation programs that `gcc -std=c17 -pedantic-errors` rejects, and slopcc rejects
them all.

### Where slopcc and GCC differ by the owner's decision

C17 is the reference (owner, 2026-12-07, §1 items 20-22); where GCC 16
(`-std=c17 -pedantic-errors`) differs, slopcc follows the text. Every case is pinned by
`tests/slopcc/sema/gcc-differences.cases` (slopcc's verdict checked by
`slopcc-sema-test`, GCC's opposite one by `slopcc-sema`):

- *A function defined without a prototype against a prototype type* (6.7.6.3p15, third
  sentence: as many parameters, each prototype parameter compatible with the promoted
  type of the definition's; `int f() {...}` is an empty identifier list): with `int f(a)
  short a; {...}`, `int (*p)(double) = f;`, `p = f`, `p == f` and passing `f` for an
  `int (*)(double)` parameter are refused, and with `int f() {...}`, `int (*p)(int) =
  f;`; GCC treats such a type as `()` and accepts them. Before the definition a `()`
  declaration still follows the second sentence.
- *A prototype with `...` and an old-style definition with the same named parameters*
  (`int f(int, ...);` with `int f(a) int a; {...}`) are compatible in both orders (the
  third sentence asks only for as many parameters, and `...` is none); GCC refuses the
  prototype after the definition (and a `int (*)(int, ...)` pointer to it).
- *What GCC `-pedantic-errors` refuses although C17 makes it no constraint* is accepted:
  casts between function pointers and `void *`, `const F f;` for a function type `F`,
  `void main(void)` (GCC refuses the last only for `main`, a hosted-environment rule
  that is no constraint); a `_Noreturn` function that can return is accepted by both.

`slopcc-sema-diff`'s 1,500 function-form cases count the first two as named
differences: in its own run 20 and 1 (of 1,500: before the answers 620 were accepted and
880 rejected by both, now 600 and 879). The function-form generator run alone over 12
seeds (18,000 cases) gives 263 and 20 cases that changed side, and no other difference.
Where GCC is stricter than C17, slopcc follows C17 too: an integer constant
expression (or null pointer constant) whose operand that is not evaluated converts a
floating constant out of range, such as `1 ? 0 : (char)1e3` or the size in `char b[1 ? 32
: (char)1e3];`, is one for slopcc and not for GCC, which takes the array for a variable
length one (6.6p4 constrains the value; an operand that is not evaluated has none, 6.6p11
and footnote 118: `2 || 1 / 0` "is a valid integer constant expression with value one";
GCC accepts that integer form). The same rule covers an undefined shift under unary `+`,
`-` or `~` in such an operand, as in `1 ? 7 : (+(64 >> 64))`: slopcc gives 7, and GCC
refuses it with `-pedantic-errors` only, but not `1 ? 7 : (0 + (64 >> 64))`.
`slopcc-sema-fuzz`'s GCC check counts both forms, each only if GCC's errors are the ones
for "not a constant" and GCC accepts the program with `(char)(1 / 0)` in place of the
floating constant, or with the unary operator written as the equal binary operation on the
refused line. One case of each is in `gcc-differences.cases`.

### Where slopcc and GCC give different values (both accept)

An automatic struct or union initialized from a value and then, by a later designator,
in part: `struct out o = { .in = t, .in.y = 9 };` keeps `t.x` and `t.z` in slopcc:
what the value initialized explicitly is not overridden by the implicit zero. The only
justification is the agent's unverified memory of the committee's answer to DR 413 (its
text was not checked). GCC drops the whole value and gives
0, 9, 0. The same holds for a union value and a later member
(`{ .u = v, .u.t.y = 2 }`) and for a braced list inside a value
(`{ .a = av, .a.in = { 7 } }`: slopcc keeps `av.k`, GCC gives 0). This is the agent's
choice, awaiting the owners (D-113). Static objects take no struct or union values, so
`slopcc-sema-diff`'s byte-for-byte comparison of static initializers never meets it.

### Where slopcc and GCC give different types (both accept)

GCC types an expression whose value comes straight from a bit-field — the bit-field
itself, an assignment to it, `++`/`--` of it, a comma or conditional with it as an
operand — with its own narrow integer types (`unsigned char:3`). C17 gives the declared
type (`unsigned int`; 6.5.16p3: the type of the left operand after lvalue conversion),
and slopcc follows C17 (as Clang does). So `(s.u3 += 1) << 31` has type `unsigned int` in
slopcc and `int` in GCC, and `sizeof(s.u3 = 1)` is 4 in slopcc and 1 in GCC. No Slopinux
source uses bit-fields; `slopcc-sema-diff` counts these expressions instead of comparing
them.

### Not done in 14c

- Format-string checking at call sites (`format` attributes are only checked where they
  are written; §5 lists it as optional).
- Values of floating constant expressions, and with them three limits: a required
  constant expression whose operand with an evaluation error a floating condition skips
  (`static int u = 0.0 && 1 / 0;`), a cast to `_Bool` of a floating constant that may
  round to zero in its type (`(_Bool)1e-400`), and the range of a floating expression
  other than a floating constant converted to an integer type (`static int i = 1e300 +
  0;`). 14c refused the first two as not supported yet and accepted the third
  unchecked; **14e does all three** (§13).
- A clearer message for an address constant whose index has an evaluation error:
  `static int *p = &a[1 / 0];` is rejected with the generic "initializer element is not
  a constant expression (C17 6.7.9p4)", not with "division by zero"; the same for `(int
  *)0 + (long)1e300`.
- Thread features no source uses, "not supported yet" (D-200): `_Atomic` on a pointer,
  floating, struct, union, `__int128` or `void` type, on a parameter or return type, in a
  packed struct or as a packed member; `++`, `--` and compound assignment of an atomic
  object, one as an asm operand, `va_arg` of an atomic type; `__ATOMIC_CONSUME`,
  `__ATOMIC_SEQ_CST` and a weak compare-exchange.
- `__attribute__((aligned))` on typedefs, functions and parameters, and `packed` or
  `aligned` on enums or on bit-fields: "not supported yet" (no source uses them).

### Limits

Besides the parser's (§5), which bound every recursion of the analysis (statement
nesting 512, tree and type depth 1024, 16,384 members or enumerators, 1024 parameters):
aggregate nesting (struct, union and array levels) 1024 when a tag is laid out; objects
and alignments as above (2^63 - 1 bytes, alignment 2^28); at most 1024 associations in
one `_Generic` selection (`SEMA_MAX_GENERIC`: their types are compared pairwise, and no
key makes that check sub-quadratic in general, since compatible types such as `int
(*)[]` and `int (*)[3]` must meet). `else if` chains and runs of labels are walked in
loops; case labels and member names are sorted (designators and member accesses use the
member index, by binary search), enumerators resume where evaluation stopped, labels use
a slot of the identifier, lists are appended at a kept tail and growable arrays double
their capacity, so a switch of 200,000 cases, an `else if` chain of 200,000 arms or
200,000 redeclarations are analysed in linear-logarithmic time (`slopcc-sema-test` runs
every input-controlled sequence with 200,000 items, or the parser's lower limit);
`--dump-types` writes its text in 1 MiB pieces, so its size is not limited by the arena.

**Memory per token (a limit of 14a/14b, for whoever resumes).** The preprocessor and the
parser keep about 200 bytes per token in the 256 MiB arena (tokens, the syntax tree, the
types), so about 1.2 million tokens fit: 200,000 lines of `int aN = 1;` or 200,000
designated elements `[N]=1,` exceed the limit even with `--dump-tree`, and the
memory-limit message has no location (one of the diagnostics criterion 12.1 allows
without one, owner, §1 item 27). The Slopinux sources are far below it (`slopcc-diff`'s 264
preprocessing runs of every source total 3,080,620 tokens, about 11,700 per run).

## 10. Code generation for integer and pointer code (14d)

`slopcc -S file.c` compiles a translation unit to x86-64 assembly text (AT&T syntax)
that GNU `as` and `slopas` (§11) assemble; `slopcc --dump-ir file.c`
writes the intermediate representation instead. Everything that is not integer or
pointer code is refused with `FILE:LINE: error: not supported yet: ...` naming the
sub-item that adds it ("The border" below). Design decision: D-140
(docs/slopcc/DECISIONS.md), which also lists the agent's choices awaiting the owners.

### Pipeline and driver

The analysed tree (§9) → IR, one function at a time → x86-64 AT&T text → the output
file. `cgen.c` walks the translation unit in source order: each function definition is
lowered to IR (`lexpr.c`, `lmem.c`, `lstmt.c`), checked (`ir_check`), written by the
back end (`x86.c`, `asmout.c`) or as IR text (`irdump.c`) together with the static data
found in it (string literals, block-scope statics, `__func__` where it is used), and
its IR released. File-scope objects with an initializer are written where they are
defined (`ldata.c`); objects only tentatively defined are written at the end (C17
6.9.2p2). There are two passes over the tree: the first lowers everything and writes
nothing, so that every refusal, error and limit (the frame size; the memory the second
pass needs) is found before any output; the second writes, and only a failed write can
stop it.

The driver (`main.c`):

- `-S` writes `BASE.s` in the current directory (`BASE` is the input's file name
  without its directory and its last suffix: `dir/x.c` → `x.s`, `t.c.in` → `t.c.s`), or
  the `-o` file; `--dump-ir` writes to standard output or the `-o` file. `-I`, `-D`
  and `-U` work as with `-E`.
- An output file that is the input file, by name or as another name of the same file
  (device and inode), is refused (status 2).
- The output file is opened only when its first byte is written, which is after the
  first pass has found every refusal, error and limit: a program that fails to compile
  (status 1) neither creates, truncates nor removes anything, whatever the output is (a
  file, a symbolic link, a device). A write error (a full disk, a closed pipe; "cannot
  write NAME: REASON", status 1) leaves a regular file this run created removed (only
  while its name is still that file), an existing regular file empty (it was truncated
  when opened) and a device or pipe with what was written before the error. A
  successful run that writes nothing still creates the file.
- `-o -` names a file called `-` (GCC writes to standard output; D-140 item 1).
- `-c` runs `slopas` since 2026-12-19 (§15 "`slopcc -c`"). Linking is refused with a
  usage error (status 2): there is no mode without one of `-E`, `--dump-tree`,
  `-fsyntax-only`, `--dump-types`, `-S`, `-c` and `--dump-ir`. Options GCC has and slopcc does not (`-O`,
  `-g`, `-f...`, `-m...`, `-W...`, `-std=`) are "unknown option" errors, as before.
- Exit status: 0 success, 1 errors in the program or a write error, 2 a usage error.

### IR and its dump

Defined in `slopcc/ir.h`. Three-address code on virtual registers (vregs, numbered
from 1), one IR function per C function, basic blocks in layout order each ending in one
terminator. A vreg has one IR type for its whole life, `i32` or `i64` (14e added
the floating types `f32`, `f64` and `f80`, §13; 14f is to add a 128-bit one), and may be assigned more than once (the IR is not
SSA: `&&`, `||` and `?:` assign their result in two blocks). Memory operands are a
frame slot (an automatic object), a symbol (static storage, or a thread-local object,
shown as `[x@tpoff+0]`) or a vreg holding an
address, each plus a constant offset.

**Canonical values.** A value of a type narrower than 32 bits is held in an `i32` vreg
sign- or zero-extended from its width as the type's signedness says; `_Bool` is 0 or
1; `int`/`unsigned` are `i32`; `long`, `long long`, their unsigned forms and pointers
are `i64`. Every C conversion is then an explicit `ext`, `trunc` or `set ne` (to
`_Bool`). Values from outside — a parameter, a call's result — are made canonical first
(`ext` of the declared width), because the ABI leaves the upper bits of narrow values
unspecified.

Instructions: `const`, `addr`, `param`, `copy`, `load.N[s|z]` and `store.N` (N = 1, 2,
4, 8 bytes; `volatile` marked, and `seq_cst` for a read or `=` of an atomic object), `add sub mul sdiv udiv srem urem and or xor shl sar shr
neg not`, `set CC` (CC = `eq ne lt le gt ge ult ule ugt uge`), `ext.N[s|z]`, `trunc`,
`call` (direct or through a vreg; `noproto` marks a call through a type without a
prototype), `zero` and `copymem` (blocks of bytes); terminators `jmp`, `br` (non-zero),
`brcmp CC`, `ret`. `ir_check` verifies every function before it is written: each block
ends in one terminator, every operand is a vreg number in range with the right IR type
(not that it was assigned before), every branch target is set (not that the block is
placed in the function). A failure is an internal error, never wrong code.

`--dump-ir` writes one line per instruction (format in `slopcc/irdump.c`):

```
function f [global] params 2 vregs 16
  slot 1 c: size 1, align 1
  B0:
    v1:i32 = param 0
    v3:i32 = ext.1s v1
    store.1 [slot1+0], v3
    brcmp gt.i64 v5, v6 ? B2 : B3
    v14:i32 = call g(v13)
    ret.i32 v16
data ptr [global] .data size 8 align 8
  addr zeros+8
```

Block numbers are the assembly's labels (`B3` is `.LB3`). Static objects are listed as
`data NAME [global] SECTION size N align N` with `bytes`, `zero N` and `addr SYM+N`
lines. The five hand-checked cases are `tests/slopcc/codegen/ir-*.c.in` with their
`.ir` files.

### Code generation scheme

Deliberately uniform (register allocation and optimisation are 14l): every vreg has an
8-byte home in the frame; each IR instruction loads its operands into scratch registers
(`%rax`, `%rcx`; `%rdx` for division; `%rdi`, `%rsi`, `%rcx` for block operations;
`%r11` for an indirect call's target), computes, and stores the result to its home. No
value lives in a register between two IR instructions, so it works at any expression
depth and frame size; no callee-saved register other than `%rbp` is touched.

- **Frame.** `pushq %rbp; movq %rsp, %rbp; subq $N, %rsp`. Below `%rbp` come the
  frame slots (automatic objects at their alignment, at most 16), then the vreg homes;
  `N` is a multiple of 16, so `%rsp` is 16-byte aligned after the prologue. `leave; ret`
  returns. A frame is limited to 2^30 bytes ("Limits"), so every displacement fits in
  32 bits.
- **Operations.** Integer arithmetic in 32 or 64 bits by the IR type; `sdiv`/`srem`
  with `cltd`/`cqto` and `idiv`, `udiv`/`urem` with a zeroed `%edx` and `div`; shifts by
  `%cl`; comparisons with `cmp` and `setCC`/`jCC`; `_Bool` conversion is `set ne`.
- **Memory.** Loads extend (`movsbl`, `movzbl`, `movswl`, `movzwl`); stores write the
  low bytes. Bit-fields are read and written through their storage unit (1 to 5 bytes:
  with `packed`, a field can span five bytes), with shifts and masks in 64 bits; a
  compound assignment or `++` of a bit-field reads, computes in the promoted type and
  writes back once; the value of an assignment to a bit-field is the truncated value
  (C17 6.5.16p3).
- **Branches.** `&&`, `||`, `!` and comparisons in a condition become branches
  (`br`/`brcmp`), not values; a `switch` is dispatched by a binary search over the
  sorted case values (runs of four or fewer compared one by one), so its cost is
  logarithmic in the number of cases.
- **Addresses.** Small, non-PIC code model, matching the project's static non-PIE
  `ET_EXEC` link: symbols are addressed `%rip`-relative (`sym+N(%rip)`), direct calls
  are `call sym`, indirect ones `call *%r11`. An offset into a symbol of 2^24 or more is
  computed with `leaq` and an `add` instead.
- **Static data.** Initializers become `.byte`/`.zero`/`.quad SYM±N` ("What slopcc
  emits"; `ldata.c`): pieces sorted by offset, overlapping ones applied in source order
  (later initializers override earlier ones, C17 6.7.9p19), gaps zero-filled, so time
  and memory follow the number of initializer elements, not the object's size. Sections:
  `const` and not `volatile` → `.rodata`; nonzero contents → `.data`; else `.bss`. An
  array of 16 bytes or more is aligned to at least 16 (System V ABI 3.1.2, which
  GCC-compiled code relies on). An object declared several times gets the strictest
  alignment that any of the declarations asks for with `_Alignas` or `aligned`, wherever it
  stands: before or after the definition, or a block-scope `extern` (C17 6.7.5p7 wants the
  definition itself to ask; where only another declaration does, this is what GCC does).
  Every string literal is its own `.Lstr` object in
  `.rodata` (not merged).
- **Thread features.** Below, "Thread-local and atomic objects".
- **`main`.** Reaching the `}` that ends `main` returns 0 (C17 5.1.2.2.3); any other
  function returns whatever `%eax` holds (undefined if the value is used, 6.9.1p12).
- **Inline definitions** (external linkage, every file-scope declaration `inline`, none
  `extern`, C17 6.7.4p7) are not emitted: another translation unit provides the external
  definition.

### Thread-local and atomic objects

Added 2026-12-19 for D-200 (the choices left open: D-140 items 24-27).

**`_Thread_local`.** Objects defined in the unit or declared `extern`, at file or block
scope, are compiled with the **local-exec** model of "ELF Handling For Thread-Local
Storage" (x86-64, variant II), which a static executable allows for every object: the
linker knows its offset from the thread pointer.

| Use | Code |
|---|---|
| read, write | the ordinary instruction with the operand `%fs:x@tpoff` or `%fs:x@tpoff+N` |
| address (`&x`, an array, a structure copied with `rep movsb`) | `movq %fs:0, %rax` and `addq $x@tpoff+N, %rax` (or both with `%rdi`) |

The linker replaces `x@tpoff` (`R_X86_64_TPOFF32`) with the object's offset in the
`PT_TLS` segment minus the segment's size rounded up to its alignment, a negative number:
the thread's block ends at the thread pointer. `sloplibc/src/static-tls.c` lays each
block out exactly so (`tp - span`, `span` the rounded size), copies `.tdata` there, leaves
`.tbss` zero, aligns the thread pointer to the segment's alignment, and stores the thread
pointer at `%fs:0`, which the psABI requires and the address computation reads. An object
with a nonzero byte goes to `.tdata`, every other one to `.tbss`, `const` or not. The
address of a thread-local object is no address constant (the analysis refuses it, §9).

**`_Atomic`** (integers and enumerations of 1, 2, 4 and 8 bytes; §9). A read and an `=`
are sequentially consistent (C17 6.2.6.1p9) and go through the IR as `load … seq_cst`
and `store … seq_cst`:

| Access | Code | Why it is enough |
|---|---|---|
| read | `mov`, `movzbl`, `movsbl`, `movzwl`, `movswl` from memory | an aligned load of up to 8 bytes is atomic, and a load is ordered before every later load and store (Intel SDM Vol. 3, "Memory Ordering") |
| `=` | `xchgb`, `xchgw`, `xchgl`, `xchgq` with memory | a store alone may be overtaken by a later load from another address. `xchg` with memory locks without a prefix, and locked instructions have one total order that loads and stores do not cross |

The layout keeps every atomic object at its natural alignment (atomic members of packed
structures are refused in §9). The value of the assignment is the converted right operand;
the object is not read again. The lvalue's type decides, not its form: a generic selection
and a compound literal of atomic type are accessed the same way. An atomic object's
initializer is an ordinary store, and a
structure with atomic members is copied like any other (since 14f with loads and stores up
to 16 bytes, §14). An atomic object as a whole
expression statement is read, as a `volatile` one is.

**For the later sub-items.** 14k: nothing here needs a check of its own; a
`store … seq_cst` must stay one instruction. 14l: an access with a memory order must not
be removed, duplicated, split or merged, and no other memory access may move across it;
the thread pointer does not change within a function, so `%fs:0` may be read once.

### Calling convention (System V ABI 3.2.3, scalars)

- Arguments 1-6 in `%rdi %rsi %rdx %rcx %r8 %r9` (32-bit values in the 32-bit
  registers), the rest in 8-byte stack slots, the seventh at `0(%rsp)` at the call: the
  caller reserves a multiple of 16 bytes (`subq`), stores with `movq`, and frees them
  after the call (`addq`); `%rsp` is 16-byte aligned at every `call`.
- A `char`, `short` or `_Bool` argument is passed as its canonical value: extended to 32
  bits by its type's signedness, `_Bool` as 0 or 1. The ABI requires only the low 8 or 16
  bits; GCC and Clang extend to 32 bits and Clang relies on it, so slopcc does both
  sides: it extends what it passes and does not rely on it when receiving (each
  parameter and each call result is extended again from its declared width).
- Results in `%eax`/`%rax`; a narrow result is extended by the caller.
- A call through a function type without a prototype sets `%al` to 0 (the number of
  vector registers used, which a variadic callee would read; slopcc passes none) and
  passes the promoted arguments (6.5.2.2p6). An old-style definition receives promoted
  arguments and converts each to its declared parameter type (6.9.1p10).
- Callee-saved registers (`%rbx %rbp %r12-%r15`): only `%rbp` is used, and restored by
  `leave`. The red zone is not used.
- `tests/slopcc/run/abi.c.in` and `abi.gcc.c.in` check all of this against GCC in both
  directions, including GCC code that keeps values in every callee-saved register across
  calls into slopcc code and GCC code that stores SSE values with aligned stores.

### What slopcc emits

This is the contract with the assembler (14g): `slopas` must accept exactly this and
produce the same section contents, symbols and relocations as GNU `as`; slopcc emits
nothing else. Every line is one of the forms below. An instruction line is a tab, the
mnemonic, and, if it has operands, a tab and the operands separated by `, ` (comma,
space). A directive line is a tab, the directive, and a tab and its arguments if it has
any. A label line is the name and `:` at the start of the line. There are no comments,
no blank lines, no macros, no `.if`, no `.set`/`.equ`, no CFI directives, no `.file`
or `.loc`, no `.ident`, no string directives and no expressions other than
`symbol+N`/`symbol-N`. The file ends with a newline.

**Names.**

- C identifiers, unchanged (`[A-Za-z_][A-Za-z0-9_]*`; slopcc refuses `$` and
  universal character names in identifiers): functions and objects with linkage.
- `.LB<n>`: code labels, one per basic block, `<n>` decimal from 0, unique in the file.
- `.Lstr<n>`: string literals; `.Ls<n>`: static and thread-local objects at block scope; `.Lcl<n>`:
  compound literals at file scope. `<n>` is decimal, one counter for the three, unique in
  the file. Like every `.L` name they are local labels that do not go into the symbol
  table (GNU `as` turns a relocation against one into one against its section symbol),
  except a thread-local `.Ls<n>` that is used: its relocation names the symbol itself,
  so GNU `as` writes it to the symbol table.

**Numbers** are decimal: `-?[0-9]+`. No hexadecimal, octal or character constants.

**Directives.**

| Directive | Forms | Use |
|---|---|---|
| `.text` | no argument | before a function |
| `.data` | no argument | before a writable object with a nonzero byte |
| `.section` | `.section\t.rodata` | before a `const` (not `volatile`) object, a string literal |
| `.bss` | no argument | before a writable object that is all zero |
| `.section` | `.section\t.tdata,"awT",@progbits` | before a thread-local object with a nonzero byte, always with the flags |
| `.section` | `.section\t.tbss,"awT",@nobits` | before a thread-local object that is all zero |
| `.section` | `.section\t.note.GNU-stack,"",@progbits` | the last line of every file |
| `.globl` | `.globl\tNAME` | before the label of a function or object with external linkage |
| `.type` | `.type\tNAME, @function` and `.type\tNAME, @object` | before the label of every function and object not named `.L…`; a thread-local object is `@object` too, and the section's flag `T` makes the symbol `STT_TLS` |
| `.size` | `.size\tNAME, N` | after the label of every object not named `.L…` (never for functions) |
| `.balign` | `.balign\tN`, `N` a power of two from 2 to 2^28 | before the label of an object whose alignment is more than 1 |
| `.byte` | `.byte\tB,B,…`, 1 to 16 values 0-255, separated by `,` without a space | object bytes |
| `.zero` | `.zero\tN`, `N` ≥ 1 | `N` zero bytes; the only content of a `.bss` or `.tbss` object |
| `.quad` | `.quad\tNAME`, `.quad\tNAME+N`, `.quad\tNAME-N` | an 8-byte address constant: `R_X86_64_64` with addend `±N` against `NAME` when it is global or undefined, against its section symbol with `NAME`'s offset added when it is local (`.quad sf` for a `static` function at offset 20 of `.text` gives `.text + 20`) |

A section directive is written only when the section changes. Functions are never
aligned by a directive (the assembler would have to fill with NOPs) and objects in
`.text` do not occur. Data of an object is a sequence of `.byte`, `.zero` and `.quad`
lines whose sizes add up to the object's size; an object of size 0 has only its label.

**Registers.** 64-bit: `%rax %rcx %rdx %rsi %rdi %r8 %r9 %r11 %rbp %rsp`; 32-bit: `%eax
%ecx %edx %esi %edi %r8d %r9d`; 16-bit: `%ax`; 8-bit: `%al %cl`. No other register.

**Memory operands** (`M` below):

- `D(%rbp)`: `D` a signed decimal in 32 bits (it may be 0 or positive).
- `(%rcx)`, `(%rdi)`, `D(%rcx)`, `D(%rdi)`: `D` a nonzero signed decimal in 32 bits.
- `NAME(%rip)`, `NAME+N(%rip)`, `NAME-N(%rip)`: `N` from 1 to 2^24 - 1. The operand is
  the last part of every instruction that uses it (no immediate follows a `%rip`
  operand), so the displacement field ends the instruction. Relocations, as GNU `as`
  makes them: none when `NAME` is a local symbol (a `static` function or object, or a
  `.L` name) defined in the same section as the instruction, which GNU `as` resolves
  itself (in slopcc's output that is a `static` function referenced from `.text`:
  `leaq sf(%rip), %rax`); otherwise `R_X86_64_PC32` with addend `±N - 4`, against
  `NAME` when it is global or undefined, and against the section symbol of `NAME`'s
  section, with `NAME`'s offset in it added to the addend, when it is local (`sv(%rip)`
  for a `static int sv[4]` at offset 12 of `.bss` gives `.bss + 8`).
- `%fs:NAME@tpoff`, `%fs:NAME@tpoff+N`, `%fs:NAME@tpoff-N`: a thread-local object, `N` as
  above: an absolute address with the segment prefix, `R_X86_64_TPOFF32` against `NAME`
  with addend `±N`, always against the symbol, local or not. `NAME` may be undefined; GNU
  `as` then makes it `STT_TLS`. It stands wherever `NAME(%rip)` may, except in `leaq`.
- `%fs:0`: only as `movq %fs:0, %rax` and `movq %fs:0, %rdi`.
- `N(%rsp)`: `N` a non-negative multiple of 8 (written also when 0, as `0(%rsp)`), only
  as `movq %rax, N(%rsp)`.

No index register and no scale is ever used. `I` below is an immediate `$D`.

**Instructions.** Every mnemonic carries its size suffix, except where the operand
size is fixed (`cltd`, `cqto`, `leave`, `ret`, `call`, jumps, `setCC`, `rep movsb`,
`rep stosb`).

| Mnemonic | Operand forms |
|---|---|
| `pushq` | `%rbp` |
| `movq` | `%rsp, %rbp`; `M, R64` with `R64` one of `%rax %rcx %rdx %rsi %rdi %r8 %r9 %r11`; `R64, M` with `R64` one of `%rax %rcx %rdx %rsi %rdi %r8 %r9`; `I, D(%rbp)` (never another memory operand) and `I, %rax`, `I, %rcx` with `I` in signed 32 bits (sign-extended); `%rax, N(%rsp)` |
| `movabsq` | `I, %rax` and `I, %rcx` with `I` a signed 64-bit value outside the 32-bit range |
| `movl` | `M, R32` and `R32, M` with `R32` one of `%eax %ecx %edx %esi %edi %r8d %r9d`; `I, D(%rbp)` (never another memory operand) with `I` in signed 32 bits; `$0, %eax`; `%eax, %eax` (zero-extends) |
| `movw` | `%ax, M` |
| `movb` | `%al, M` |
| `movsbl`, `movzbl` | `M, %eax`; `%al, %eax` |
| `movswl`, `movzwl` | `M, %eax`; `%ax, %eax` |
| `movslq` | `%eax, %rax` |
| `xchgb xchgw xchgl xchgq` | `%al, M`; `%ax, M`; `%eax, M`; `%rax, M` (a store to an atomic object; no `lock` prefix) |
| `leaq` | `M, %rax`; `M, %rdi` (`M` never a `%fs:` operand) |
| `addl subl imull andl orl xorl` | `%ecx, %eax` |
| `addq subq imulq andq orq xorq` | `%rcx, %rax` |
| `xorl` | also `%edx, %edx` and `%eax, %eax` |
| `shll sarl shrl` | `%cl, %eax` |
| `shlq sarq shrq` | `%cl, %rax` |
| `negl notl` | `%eax` |
| `negq notq` | `%rax` |
| `cltd`, `cqto` | none |
| `idivl divl` | `%ecx` |
| `idivq divq` | `%rcx` |
| `cmpl` | `%ecx, %eax` |
| `cmpq` | `%rcx, %rax` |
| `testl` | `%eax, %eax` |
| `testq` | `%rax, %rax` |
| `sete setne setl setle setg setge setb setbe seta setae` | `%al` |
| `je jne jl jle jg jge jb jbe ja jae` | `.LB<n>` |
| `jmp` | `.LB<n>` |
| `call` | `NAME` (a function: `R_X86_64_PLT32` with addend -4 for a global or undefined symbol, as GNU `as` does; none for a `static` function, which is in `.text` like the call and which GNU `as` resolves itself); `*%r11` |
| `subq`, `addq` | `I, %rsp` with `I` a positive multiple of 16 below 2^31 |
| `addq` | also `$NAME@tpoff, R64`, `$NAME@tpoff+N, R64` and `$NAME@tpoff-N, R64` with `R64` `%rax` or `%rdi`, directly after `movq %fs:0, R64`: `R_X86_64_TPOFF32` in the 32-bit immediate |
| `leave`, `ret` | none |
| `rep movsb`, `rep stosb` | none (the mnemonic is written as `rep movsb`, with one space) |

**Branches.** Conditional and unconditional jumps go only to `.LB<n>` labels of the
same function. slopcc does not choose their size: GNU `as` relaxes them to the short
form (rel8) when the target is in range and uses rel32 otherwise, and `slopas` relaxes
them identically (§11 "Layout and relaxation").

### The border: what 14d refuses

Each is a `FILE:LINE: error: not supported yet: WHAT` (status 1) at the construct, one
per function or object (the first in it; the other functions and objects are still
checked, so one run lists every function that needs a later sub-item). The cases are
in `tests/slopcc/codegen/refused.cases`. 14d also refused floating-point code and
floating initializers; 14e compiles them (§13, which lists its one new refusal).

| WHAT | Refused where | Sub-item |
|---|---|---|
| `variadic function definitions` | a definition with `...` | 14f |
| `calls to variadic functions` | any call through a type with `...` (`printf` and the like) | 14f |
| `structure or union passed by value` | a parameter (in a definition) or an argument of structure or union type | 14f |
| `structure or union returned by value` | a definition returning one, or a call whose result is one | 14f |
| `__int128 arithmetic` | any value of type `__int128` or `unsigned __int128` in a function; any automatic object holding one (as for floating objects) | 14f |
| `__int128 objects` | a static object of such a type with an initializer | 14f |
| `__builtin_NAME`, `__atomic_NAME` | every other builtin call (`__builtin_clz`, `__builtin_bswap32`, `__builtin_mul_overflow`, `__builtin_unreachable`, `__builtin_trap`, `__builtin_thread_pointer`, `__builtin_va_*`, `__atomic_load_n` and the other five, ...) | 14f |
| `__asm__ statements` | any `__asm__` statement | 14f |
| `__asm__ outside a function` | a file-scope `__asm__` | 14f |
| `automatic objects aligned to more than 16 bytes` | an automatic object, declared or a compound literal, with `_Alignas` or `aligned` above 16 (the frame is aligned to 16 only; no source asks for more) | none planned |
| `an initializer that overwrites part of an address constant` | a static initializer where a later element overwrites some but not all bytes of an address (ELF has no relocation for part of an address); no program reaches it since 14c drops overridden elements (a static object's elements never overlap), so it has no refusal case any more and stays as a guard (D-140 item 12) | none planned |

Where no floating or 128-bit value is computed, those types are compiled (D-140 item
22): pointers to them (arithmetic and differences included), copies of structures that
hold them made through pointers, `sizeof` and `_Alignof`, and static objects of them
that are zero (a floating or `__int128` static initializer is refused, rows above).

Everything else in C17 integer and pointer code is compiled: every integer type and
`_Bool`, enumerations, pointers, arrays, structures and unions (members, bit-fields,
whole-structure assignment, compound literals), every operator, every statement,
functions with and without prototypes (old-style definitions included), direct and
indirect calls, objects with every storage duration (thread storage included) and linkage,
reads and assignments of `_Atomic` integers, every initializer
form, string literals of every encoding, `__func__`, `_Static_assert`, `_Alignas` (up to
16 for automatic objects), `_Noreturn`, and the attributes the sources use (`format`,
`noreturn`, `noinline`, `fallthrough` need no code; `packed` and `aligned` act through
the layout of §9).

**Whole-structure assignment** (also initialization from a structure value and
compound literals) copies the bytes with `rep movsb` and zeroes with `rep stosb`, so
slopcc never emits a call to `memcpy` or `memset` (sloplibc provides them, but a call
the source does not contain would be a hidden dependency; D-140, choice 3).

**Undefined behaviour in the source.** slopcc compiles every program the analysis
accepts, without crashing and with no output cut short (names and lines of any length),
whatever it does at run time: the operations are emitted as
written and the processor's result follows (division by zero and `INT_MIN / -1`
raise SIGFPE, shift counts are masked to 5 or 6 bits, signed overflow wraps, no bounds
are checked). A constant subexpression whose evaluation is undefined (`1 / 0` in a
function body) is not folded but evaluated at run time (§9, `cerr`). Trapping on
undefined behaviour is 14k.

### Limits

Each is an error, never a crash and never partial output: every one is found by the
first pass, before anything is written. The frame limit and names far longer than any
buffer have tests (`slopcc-codegen-test`, `tests/slopcc/run/longnames.c.in`).

- Names and output lines: no limit of their own. A symbol name of any length is written
  whole (the run test uses names of 153 to 100,000 characters); the bound is the
  translation unit's memory (256 MiB, shared with the preprocessor and the analysis).
- Memory of the writing pass: the first pass checks that the translation unit's arena
  can hold what the second pass needs (as much as the first took, and an output buffer
  of 1 MiB plus the longest line); otherwise "memory limit of 268435456 bytes exceeded"
  before anything is written.
- IR of one function: 256 MiB (the arena; "function too large").
- Virtual registers of one function: 2^24.
- Frame of one function: 2^30 bytes ("function frame too large", found by the first
  pass, also with `--dump-ir`), so displacements fit in 32 bits.
- Code labels and generated data labels of one translation unit: 2,000,000,000 each.
- One run of overlapping initializer pieces, and one string literal: 2^31 bytes
  (larger zero-filled objects are fine: gaps are `.zero`).
- Offsets of a symbol operand: below 2^24 in magnitude; larger ones are computed in a
  register instead (not an error).
- Recursion of the code generator follows the parser's limits (expression and statement
  nesting, §5), which `tests/slopcc/run/deep.c.in` reaches; `else if` chains, case and
  label runs are walked in loops.

### Tests

| Suite | What it checks |
|---|---|
| `slopcc-run-test` | `tests/slopcc/run/`: 17 programs (`abi`, `arith`, `basic`, `bitfields`, `calls`, `conversions`, `deep`, `fallthrough`, `initializers`, `longnames` (names of 153 to 100,000 characters), `mainend` (`main` reaching its closing brace after a call that left 7 in `%eax`), `misc` with two translation units, `overrides` (overriding initializers and zero-fill elements, static and automatic), `pointers` (also run-time indexes on elements of 3, 5, 6 and 7 bytes), `statements`, `structs`, `threads` (D-200: thread-local objects of every width, alignment, kind and scope in three translation units, one of them GCC's, so that each compiler uses the other's; atomic objects read and assigned at every width; four real threads that each start from the initial values and keep their own copies; a value handed over with an atomic flag; 20,000 rounds of store buffering, which an ordinary `mov` instead of `xchg` fails)), each built twice: by slopcc (`-S`, slopcc-ubsan must give the same text, GNU `as`) and by GCC with the project's CFLAGS, both linked against sloplibc like the project's programs and checked by the ELF audit; both must print exactly `NAME.out` (checked by hand where it can be: the boundary values, layouts and byte dumps; GCC's agreement shows the rest) and exit with the status the first line states. `abi.gcc.c.in` is always compiled by GCC, so calls cross between the compilers both ways; the test checks on GCC's assembly that `g_keep` really keeps values in every callee-saved register. Children run through `tests/slopcc/childrun.py`: no core dumps, and a time-out is reported as one (`test_run_selftest.py`, run after the programs) |
| `slopcc-codegen-test` | the IR dump cases (`tests/slopcc/codegen/ir-*.c.in`, exact `.ir`, and `-S` accepted by GNU `as`), every refusal of "The border" with its exact diagnostics (`refused.cases`, with `-S` and `--dump-ir`; a refusal creates no output file and leaves an existing one as it was), the driver (default output name and directory, `-o`, `-o -`, `-c`, the output equal to the input by any name, a `.S` file refused by `-S` and `--dump-ir` without output (D-214), unwritable output, a symbolic link as output, a write error part way through a created and an existing file), the frame limit (also with `--dump-ir`, and found before anything is written to a pipe), the memory limit (near it a run either compiles or writes nothing; slopcc only), static `_Bool` objects from address constants, what is compiled although floating or `__int128` types are involved, the agent's choices of D-140 that a program can observe ("choices": order of evaluation, sections, `.L` names, volatile accesses, bit-field widths, ...), the instructions, sections, flags and symbol types of thread-local and atomic objects ("threads"), an `=` to an atomic object of each width as one `xchg`, whether named, thread-local, a member or reached through a pointer or an index ("atomic stores"; no run test can show it but one width of one form), the section alignment and symbol offset, after assembling, of objects whose alignment one of several declarations asks for (22 shapes: `extern`, tentative, initialized, `const`, `static`, thread-local, block-scope `extern` and `static`), the same output on every run; on slopcc and slopcc-ubsan |
| `slopcc-codegen-fuzz` | 10,000 generated programs (`tests/slopcc/codegen_fuzz.py`, seed 14) free of undefined behaviour by construction (its docstring lists how), a quarter of their global objects thread-local and a fifth atomic, in units of 100, built by slopcc (and slopcc-ubsan, which must give the same text) and by GCC `-O2`; the outputs must agree |
| `slopcc-codegen-sources` | every real C source (the `slopcc-diff` set without its `.S` files, plus the four C sources of `NOT_BUILT`: 373 runs on 2026-12-20 on 14g's branch, 377 on 14f's with 14g merged, 376 on 14h's, 388 on 14h's with 14g merged, 392 on `main` with 14f, 14g and 14h, 393 with 14i) compiled with `slopcc -S` and its real options, by slopcc and slopcc-ubsan: each run compiles (same text from both builds, accepted by GNU `as`; `slopcc -c` writes the object slopas makes of it, §15) or is refused with "not supported yet" only, counted by reason; anything else fails |

### Real sources

Since 14f every run compiles (§14 "Real sources"). Before it,
`make slopcc-codegen-sources` (2026-12-20, on the 14h branch, with 14e and the sources of `slopas`,
`slopld` and `sloparc`, x86-64 container): of the 388 runs of C sources, 102 compile and
assemble (154,458 lines of assembly), 286 are refused, none fails, and none is refused
for floating point (2026-12-19, without the three tools, 358 runs: 103 / 255 / 0;
2026-12-20, with `slopas` alone, 373 runs: 102 / 271 / 0, and with 14h's
sources alone, 376 runs: 101 / 275 / 0, 149,321 lines; 2026-12-13, before the thread
library, 316 runs: 92 / 224 / 0; 14d refused 25 of those for floating-point code and 2
for floating initializers). Of the 92,
only the runs of `sloplibc/src/printf-float.c` and `sloplibc/src/time.c` contained
floating instructions; `run/libcfloat` runs both. A refused run reports every construct
it meets, one per function; the reasons (runs, then constructs):

| Runs | Constructs | Reason (sub-item) |
|---|---|---|
| 238 | 1,160 | call of a variadic function (14f) |
| 29 | 112 | structure or union passed by value (14f) |
| 26 | 234 | structure or union returned by value (14f) |
| 24 | 45 | definition of a variadic function (14f) |
| 16 | 22 | `__atomic_load_n` (14f) |
| 13 | 23 | `__atomic_store_n` (14f) |
| 12 | 14 | `__asm__` statement (14f) |
| 11 | 19 | `__atomic_add_fetch` (14f) |
| 5 | 5 | `__builtin_clzl` (14f) |
| 4 | 4 | `__builtin_ctzl` (14f) |
| 4 | 10 | `__builtin_memcpy` (14f) |
| 3 | 6 | `__int128` arithmetic (14f) |
| 1 | 2 | `__int128` object (14f) |
| 1 | 1 | `__asm__` outside a function (14f) |
| 1 | 1 | `__atomic_compare_exchange_n` (14f) |
| 1 | 2 | `__atomic_exchange_n` (14f) |
| 1 | 1 | `__atomic_sub_fetch` (14f) |
| 1 | 2 | `__builtin_bswap16` (14f) |
| 1 | 2 | `__builtin_bswap32` (14f) |
| 1 | 1 | `__builtin_mul_overflow` (14f) |
| 1 | 1 | `__builtin_thread_pointer` (14f) |
| 1 | 1 | `__builtin_trap` (14f) |
| 1 | 1 | `__builtin_unreachable` (14f) |
| 1 | 1 | `__builtin_va_arg` (14f) |
| 1 | 1 | `__builtin_va_copy` (14f) |

The floating functions that 14d refused now reach their other constructs, which is why
the `__asm__` and structure counts grew: sloplibc's maths (`sloplibc/src/math*.c`) uses
`__asm__` (`math.c`, `xpair.h`) and returns pair structures by value.
So `printf`-style calls alone kept most programs out until 14f.

## 11. The assembler `slopas` (14g)

```
slopas [--64] -o OUTPUT.o INPUT.s
```

`slopas` reads one file of GNU `as` AT&T x86-64 syntax (already preprocessed; `.S`
files go through `slopcc -E -P` first) and writes an ELF64 relocatable object whose
section contents, symbols and relocations are those GNU `as` 2.47 writes for the same
input. Everything outside the subset below is refused with `FILE:LINE: error:` naming
the construct; nothing is assembled differently from GNU `as`. It is a separate binary
(`build/bin/slopas`), compiled and linked like every C component (static, sloplibc,
ELF-audited), with the UBSan trap build `slopas-ubsan` and the fuzz driver
`slopas-fuzz`. Decision D-142 (`docs/slopcc/DECISIONS.md`) records the design and the
agent's choices awaiting the owners (also listed in §8).

### Survey: the language slopas accepts

The subset is what three sources use, surveyed on 2026-12-12 in the `slopinux-dev`
container (GCC 16.2.1, GNU as 2.47):

1. sloplibc's `arch/x86_64/start.S` and `syscall.S` after `slopcc -E -P` with their
   build options: `.section` (`.text` and `.note.GNU-stack`), `.globl`, `.type`,
   `.size`; `movq`, `lea`, `call`, `hlt`, `syscall`, `ret` and `mov`, `xor`, `and`
   without a size suffix (the size comes from a register operand).
2. `gcc -S` of every C source of every audited binary with the build's real options
   (the compile commands of `make -n -B` of every audit stamp, as `slopcc-diff` finds
   them; 511 runs after removing identical ones): 475,640 instructions with 242
   mnemonic spellings (the most frequent `movq` 89,754, `movl` 64,385, `call` 38,262;
   integer, SSE2 moves and arithmetic, x87, `cmovCC`, `setCC`, `rep movsl`, `bswap`,
   `bsr`, `bt*`, `shld`/`shrd`) and 22 directives (`.quad` 300,345, `.zero`, `.value`,
   `.long`, `.byte`, `.string`, `.p2align`, `.align`, `.section`, `.type`, `.size`,
   `.ascii`, `.globl`, `.text`, `.file`, `.ident`, `.base64`, `.local`, `.comm`,
   `.data`, `.bss`, `.set`); sections `.rodata.str1.1`, `.rodata.str1.8`,
   `.rodata.cstN` (4, 8, 16, 32), `.rodata`, `.text.unlikely`, `.text.startup`,
   `.note.GNU-stack`. No `.cfi_*` (the build uses `-fno-asynchronous-unwind-tables`),
   no `.loc` or debug sections, no relocation operator (`@PLT`, `@GOTPCREL`), no
   section group, no TLS.
3. The 14d code generator's contract (§10 "What slopcc emits" on the 14d branch) and its
   run-test programs (`tests/slopcc/run/`), assembled from the 14d branch's `slopcc -S`
   in a scratch build: a subset of 2 plus `.balign` up to 2^28 and `rep movsb`/`rep
   stosb`.

After the merge with `main` through 14c (2026-12-13), `slopas-diff` met one construct
more in the build's own sources: `rep bsfq` (20 uses, all in `sloplibc/src/malloc.c`,
GCC's code for `__builtin_ctz`), now accepted with GNU's bytes (`encode.txt`). The
inputs then held 244 mnemonic spellings (`rep` forms counted with their instruction)
and the same 22 directives.

After the merge with `main` that brought threads (surveyed again 2026-12-19), GCC's
output for the build's own sources and `sloplibc/arch/x86_64` held these further forms,
now accepted (D-142 choices 26-34; the feature is the owners' D-200):

- thread-local access, local-exec: `%fs:0`, `%fs:(%rax)`, `%fs:x@tpoff` and
  `%fs:x@tpoff+4`, `addq $x@tpoff, %rax`, `leaq x@tpoff(%rax), %rax`; initial-exec:
  `movq x@gottpoff(%rip), %rax` (undefined `extern` variables);
- atomics: `lock` with `xaddq`, `addl`/`addq`, `subq` and `cmpxchgl`, and `xchg` with a
  memory operand (no `lock`: the processor locks it by itself);
- `.section .tdata,"awT",@progbits` and `.section .tbss,"awT",@nobits`;
- in `tests/rust/optional-init.c`, file-scope `__asm__` with `.pushsection`,
  `.popsection` and `.quad 1, tls_probe@dtpoff`;
- in two more `.S` files, `sigreturn.S` and `thread-start.S`, integers with the suffix
  `L` (`$11L`, from the system call numbers of `slop_syscall.h`).

What slopcc itself needs is a subset: local-exec access and the atomics above (see
"Handoff" for the spellings).

The instruction table (`slopcc/astab.c`, 429 rows: mnemonic, sizes, operand classes,
encoding) was written from the Intel SDM Vol. 2 and the AMD APM Vol. 3 for exactly the
mnemonics of the survey, with every operand size and addressing form those
instructions have; it was not taken from any other assembler. Two rows came later from
the compiler's own output (2026-12-13): `fnstsw` with a 16-bit memory operand (`dd /7`)
and with `%ax` (`df e0`, the operand class `ax`), which the `__asm__` statements of the
run-test program `asm.c.in` on the 14i branch use. `fnstsw` without an operand, with a
`w` suffix and the waiting form `fstsw` are refused, as for `fnstcw` (D-142 choice 24).
Four more rows came with the thread features (2026-12-19): `cmpxchg` (`0f b0`, `0f b1`)
and `xadd` (`0f c0`, `0f c1`), in every operand size.

### Syntax

- A line is statements separated by `;`; `#` starts a comment (both outside strings),
  also directly after a label or an operand of any kind (`obj/comments.s`). `#NO_APP` as
  the first line is refused (D-142 choice 40).
  A statement is labels (`name:`, numeric `0:` to `99:` referred to as `Nb`/`Nf`),
  then a directive, an instruction, `name = expression`, or nothing. A line may be as
  long as the input (the owners' decision of 2026-12-13, D-142 choice 22).
- The location counter `.` can be read in every expression (`obj/dot-read.s`) but not
  assigned: `. = .+8`, `.set ., 8` and `.equ ., 8` are refused with "assignment to . (the
  location counter) is not supported" (D-142 choice 41, `err/dot-assign.s`), and so is
  `.org`. Padding is written with `.zero`, `.skip` or an alignment directive.
- Names: letters, digits, `_` and `.` (not `$`, which GNU `as` allows; D-142 choice
  16); mnemonics, registers and directives in lower case only. `.L` names and names that
  begin with two dots (`..`, `..foo`, `...`) are local labels that go into the symbol
  table only when a relocation needs them or a directive makes them global or weak (in a
  mergeable section with a non-zero addend, as GNU `as` does).
- A section's name is not a symbol (D-142 choice 25, the fix the maintainer requested in
  the review of 2026-12-13): `jmp .text`, `.quad .data`, `leaq .rodata(%rip)`, `.globl
  .data.a`, `.set x, .bss` and a label `.text:` are refused ("section name .text used as
  a symbol (not supported)", "… used as a label …"), where GNU `as` would take the
  section. The check runs after the last line, so a name used before its `.section`
  line is refused too, at the line of its first use or definition. A name that never
  names a section of the file (`.quad .foo` with no `.section .foo`) is an ordinary
  undefined symbol, as in GNU `as`; `.comment` names a section only after `.ident`, and
  `.note.gnu.property` never does.
- Expressions (64-bit two's complement, GNU precedence): unary `-` `~` `+`; `*` `/`
  `%` `<<` `>>`; `|` `&` `^`; `+` `-`; numbers in decimal, `0x`, `0b` and octal, with or
  without one suffix `L` (D-142 choice 34); `.`; parentheses. `>>` is a logical shift and `/` and `%` are signed, as in GNU `as`. A value is `symbol - symbol + constant` with at most one of each; only
  constants take part in the other operators. A difference of two labels of the same
  section is folded when both are defined and no relaxable jump or alignment lies
  between them when it is read (GNU's rule; then it can select a short form);
  otherwise it is computed after layout, and refused unless both are labels of one
  section. Refused: character constants, `!`, comparisons, `&&` `||`.
- Relocation operators (D-142 choice 29): `symbol@tpoff`, `symbol@gottpoff` and
  `symbol@dtpoff`, in lower case, directly after a symbol name, with a constant added
  or subtracted (`x@tpoff+4`, `4+x@tpoff`). "Thread-local storage" below says where
  each is accepted. Refused: every other operator (`@PLT`, `@GOTPCREL`, `@tlsgd`,
  `@tlsld`, …) and `x+4@tpoff`.
- Strings: `\b \f \n \r \t \\ \" \'`, octal `\NNN` (at most three digits, up to 255)
  and `\xH`/`\xHH`. An octal escape with a digit 8 or 9 among its three digits is
  refused: GNU `as` reads them as octal digits (`"\18"` is 0x10; D-142 choice 20).
- An operand may be as long as its line (slopcc writes symbol names of any length).

### Instructions

Operand classes: general registers of the row's size (`%al`…`%r15b`, `%ah`…`%bh`
without REX, `%ax`…, `%eax`…, `%rax`…), the accumulator, `%cl`, `$1`, immediates
(full, sign-extended 8-bit, 8-bit from -128 to 255, 8-bit from 0 to 255 for the
shift and rotate counts of 16-, 32- and 64-bit operands, `shld`/`shrd`, `bt*` and the
`psrl*`/`psll*`/`psra*` counts, where GNU `as` refuses negative counts too, 64-bit for
`movabsq`), memory
(`disp(base, index, scale)` with 64-bit registers, `disp` a constant or `symbol ±
constant`, absolute addresses, `symbol(%rip)`; with `%fs:` in front, see below), `%xmm0`…`%xmm15`, `%st`/`%st(N)`,
branch targets and `*` indirect operands. The size comes from the suffix or from a
register operand; an instruction whose size cannot be known is an error ("no size
suffix and no register operand"). Conditional families take every GNU spelling of the condition (`jnae`,
`setnbe`, `cmovpe`, …). The encodings and the choices among equivalent ones are GNU's
(D-142, "Encoding"). Refused: other mnemonics and operand combinations, segment
registers as operands and overrides other than `%fs:`, 32-bit and 16-bit addressing,
prefixes other than `lock` (below) and `rep` (only `rep`, `repe` or `repz` with `movs`/`stos` and with `bsf`, which GCC writes for
`__builtin_ctz`: `f3 0f bc` is `tzcnt`, which CPUs without it run as `bsf`), a jump to an absolute address, `call`/`jmp` targets
other than `symbol ± constant`, `jmpq` with a direct target (GNU `as` refuses it too;
`callq` and `jmpq *` are accepted).

**`%fs:` (D-142 choice 27)** stands before any memory operand except a `%rip`-relative
one and gives the prefix `64`: `%fs:0`, `%fs:(%rax)`, `%fs:8(%rax,%rcx,4)`,
`%fs:x@tpoff`, `%fs:x@tpoff(%rax)`, also behind `*` in an indirect branch. Refused:
`%fs:` with `%rip`, with a symbol that has no `@tpoff`, and with `lea`, which ignores it.

**`lock` (D-142 choice 28)** stands in the same statement before `adc`, `add`, `and`,
`btc`, `btr`, `bts`, `cmpxchg`, `dec`, `inc`, `neg`, `not`, `or`, `sbb`, `sub`, `xadd`,
`xchg` and `xor` (the list of the SDM's LOCK page without `cmpxchg8b` and
`cmpxchg16b`, which have no row) when the destination is a memory operand; for `xchg`
either operand may be the memory one. Every other use is an error.

Prefixes come in GNU's order: `64`, `66`, then `f0` or `f3`, then a mandatory prefix
of the opcode, then REX.

The `.note.gnu.property` bits are GNU's: x86 always; x87 for the rows marked `X87`
(`fcomi`, `fcomip`, `fucomi`, `fucomip`, `fcmovCC`); XMM for every row with an XMM
operand class or marked `XMM`, whatever the operands (`cvttsd2si (%rax), %eax` sets it).
`tests/slopcc/as/rows.txt` checks this for every row against GNU `as`.

### Directives

| Directive | Accepted forms |
|---|---|
| `.text`, `.data`, `.bss` | no argument (subsections refused) |
| `.section` | `NAME`, `NAME,"FLAGS"`, `NAME,"FLAGS",@TYPE`, `NAME,"FLAGS",@TYPE,ENTSIZE` with flags `a w x M S T` (`S` only with `M`, an entry size only with `M`, `T` only for `.tdata` and `.tbss`) and types `@progbits @nobits @note`; a name without flags only for `.text*`, `.data*`, `.rodata*`, `.bss*` and `.note.GNU-stack`, with GNU's default attributes; names GNU treats specially only as "Section names" below says |
| `.pushsection`, `.popsection` | the arguments of `.section`, at most 64 deep (no subsection); `.popsection` goes back to the section before, an error without a `.pushsection` (D-142 choice 33) |
| `.globl`/`.global`, `.weak`, `.local`, `.hidden`, `.protected`, `.internal` | a list of names; an undefined `.weak` name that nothing refers to is not written (an undefined `.globl` one is), as in GNU `as`; a second, different visibility is refused (D-142 choice 39) |
| `.type` | `NAME, @function`, `@object`, `@notype`; only `@object` for a common symbol |
| `.size` | `NAME, EXPRESSION` (once per symbol; checked also for a symbol that is not written; not for a common symbol, D-142 choice 38) |
| `.comm` | `NAME, SIZE, ALIGNMENT`; after `.local` the symbol is allocated at the end of `.bss` |
| `.set`, `.equ`, `NAME = EXPRESSION` | a constant or `symbol ± constant` (the symbol takes its target's type and size, as in GNU `as`); a difference only if it folds; constants used before their value is known are refused where D-142 choices 36 and 37 say; `.` cannot be assigned (choice 41) |
| `.byte`, `.value`/`.short`/`.word`, `.long`/`.int`, `.quad` | expressions; values must fit (signed or unsigned); `x@dtpoff` in `.quad` only |
| `.zero`, `.skip`/`.space` (`SIZE[, FILL]`), `.fill` (`REPEAT[, SIZE[, VALUE]]`) | constants; `.fill` writes at most 4 bytes of the value, then zeros, as GNU `as`, and the value must fit those bytes |
| `.string`/`.asciz`, `.ascii`, `.base64` | string literals |
| `.uleb128`, `.sleb128` | constants or folded differences |
| `.p2align`, `.balign`/`.align` | `ALIGN[, FILL[, MAX]]`, up to 2^28 (`.align` is in bytes, as GNU `as` for x86) |
| `.file` | `"NAME"` (the file symbol); a file number is refused (debug information) |
| `.ident` | a string, appended to `.comment` |

Every other directive (`.cfi_*`, `.loc`, `.macro`, `.if`, `.rept`, `.org`, `.weakref`,
`.symver`, `.previous`, …) is refused by name.

### Section names

GNU `as` gives some section names attributes of their own. Which ones was found by
experiment with GNU `as` 2.47 (every name its documentation mentions, the names of the
ELF and GNU specifications, and every name of one or two letters after `.`, `.gnu.` and
`.gnu.linkonce.`, with and without flags and types; review round of 2026-12-12). For
these names GNU completes flags that are a subset of its own silently, warns about
others and changes the type; slopas accepts only the attributes GNU keeps and refuses
the rest (D-142 choice 18). "Or `.NAME.…`" means the name followed by a dot and more.

| Names | Accepted |
|---|---|
| `.text` or `.text.…`, `.init`, `.fini`, `.plt` | `"ax"`, with `@progbits` or no type |
| `.data` or `.data.…`, `.data1`, `.got`, `.persistent` or `.persistent.…`, `.gnu.linkonce.p` or `.gnu.linkonce.p.…` | `"aw"`, with `@progbits` or no type |
| `.rodata` or `.rodata.…`, `.rodata1` | `"a"`, with `@progbits` or no type |
| `.bss` or `.bss.…`, `.noinit` or `.noinit.…`, `.gnu.linkonce.b`/`.n` or followed by `.…` | `"aw",@nobits` |
| `.tdata` or `.tdata.…` | `"awT"`, with `@progbits` or no type; not without flags (D-142 choice 32) |
| `.tbss` or `.tbss.…` | `"awT",@nobits`; not without flags |
| `.note…` | `""`, `"a"` or `"x"` with a type |
| `.debug…`, `.zdebug…` | refused: debug information is not supported (D-142 choice 2) |
| `.eh_frame…` | refused: unwind tables are not supported |
| `.init_array`, `.fini_array`, `.preinit_array`, `.ldata`, `.lbss`, `.lrodata` (each or followed by `.…`), `.rel…`, `.gnu.lto_…`, `.stab…`, `.dynamic`, `.dynstr`, `.dynsym`, `.hash`, `.gnu.hash`, `.gnu.liblist`, `.gnu.conflict`, `.gnu.version`, `.gnu.version_d`, `.gnu.version_r`, `.symtab`, `.strtab`, `.shstrtab`, `.gnu_object_only`, `.gnu.linkonce.lb`/`.lr`/`.lt` (or followed by `.…`) | refused: GNU gives them a type or flags of its own |

`M` and `S` are accepted on these names only after a dot (`.rodata.str1.1`), where
GNU keeps them. `.comment`, `.interp` and `.line` with flags are written as given, as GNU
does (it only warns). `tests/slopcc/as/err/sectypes*.s` and `obj/sectypes.s` hold the
cases.

### Thread-local storage

| Form | Accepted in | Relocation |
|---|---|---|
| `x@tpoff` | a sign-extended 32-bit field: the displacement of a memory operand without `%rip` (with or without `%fs:`) and the immediate of a 64-bit instruction (`addq $x@tpoff, %rax`) | `R_X86_64_TPOFF32` |
| `x@gottpoff(%rip)` | the source of `movq` and `addq` to a 64-bit register | `R_X86_64_GOTTPOFF`, addend -4 |
| `x@dtpoff` | `.quad` | `R_X86_64_DTPOFF64` |

Refused although the field has 32 bits: `x@tpoff` in `leal`/`leaw` and in `movl $…`
(GNU `as` refuses them too: the field is not sign-extended to an address).

A label in a section with the flag `T` is written as `STT_TLS`, whatever its `.type`
says, and so is an undefined symbol used with one of the operators, as GNU `as` does. The
relocation always names the symbol, never the section symbol, so a `.L` or `..` label in
`.tdata` that is used stays in the symbol table; through a `.set` alias it names the
alias (`obj/tls-alias.s`). Symbol and operator must agree (D-142
choice 30): a thread-local label without an operator, and an operator on a constant, a
common symbol, a function or a label of an ordinary section, are errors after the last
line. Only a `jmp` or conditional jump inside the label's own section needs no operator (the
label must not be weak). An undefined symbol may be used with and without one. `x@gottpoff` inside the section that defines a local `x` is refused: GNU `as`
writes the distance to `x` itself there, not to its GOT slot, without a message.

As GNU `as` does, an object whose input uses one of the operators also has the undefined
global symbol `_GLOBAL_OFFSET_TABLE_` (no type), created before the first symbol with an
operator. No relocation refers to it (D-142 choice 31). An input may name the
symbol itself, but not define it (a label, `.set`, `=`, `.comm`, `.local`), and a reference
to it is refused in a field of 4 or 8 bytes, where GNU `as` would write a `GOTPC32` or
`GOTPC64` relocation, unless it is the target of a call or jump without an addend or has a
TLS operator (D-142 choice 35; `err/got-*.s`, `obj/got-*.s`).

### Layout and relaxation

Bytes go into the current section; a jump to a label that may still move and an
alignment become variable items; a field whose value is not known yet becomes a fixup.
After the last line every section is relaxed with GNU `as`'s algorithm (D-142,
"Relaxation"): local jumps start short, passes in address order carry the growth so far,
a forward target across an alignment is left for the next pass while growing, jumps
never shrink, passes repeat until none grows. `tests/slopcc/as/obj/relax.s` and
`relax-order.s` show the cases where this differs from the smallest layout, and every
object of `slopas-diff` and `slopas-fuzz` has GNU's sizes. A pass evaluates only the
items whose result can differ from their last evaluation (D-142, "Relaxation"): every
item in the first pass; then an alignment reached with a non-zero stretch, a short jump
across an item that changed (a backward one in the same pass, a forward one in the next;
the candidates are found among the 65 local jumps on either side of the change, and
among the "wide" jumps whose span holds more than 64 jumps, which only an addend can
make short), and a forward jump an alignment held back in the last pass. Addresses come
from a Fenwick tree of the item sizes. The result is that of evaluating every item:
3,000 random programs of jumps, labels, skips, addends and alignments gave
byte-identical objects with the old full passes, and the same as GNU `as`. A chain of
100,000 jumps that grow one per pass now assembles (`slopas-test` "bound" cases); one
shape still costs quadratic work, a long growing chain followed by many alignments that
pass the growth on (D-142 choice 22). Then the total size of the sections is checked
again with the padding and jumps, at the first alignment or jump that ends beyond the
limit. Then fixups are filled in or become relocations: `R_X86_64_PC32` against a
section symbol for local targets in other sections, `PLT32` for calls and jumps that
name a symbol without an addend, `PC32` for those with one and, as in GNU `as`, for a
call whose target was then already a label (or set to one) that was made global or weak
only later (`obj/call-binding.s`; a `.local` common symbol counts as a label there,
`obj/call-common.s`), `32S` for sign-extended
32-bit fields, `32` for zero-extended ones (`movl $sym`, `.long sym`, 16- and 32-bit
`lea`), `64`, `16`, `8`, and the three of "Thread-local storage". In a mergeable section a
PC-relative reference and one with a written addend name the label and not the section: a
numeric label is then written as `.LN^BK` (the K-th definition of N) and `.` as `L0^A`,
GNU's names (`obj/merge-numeric.s`, `obj/merge-alias.s`); a jump to a label there is
`PC32`, and a `call` follows the rule above. The object writer refuses a relocation whose symbol is not
in the symbol table as an internal error, so none can refer to symbol 0. A `.set` alias of a label is local when the alias is local,
whatever the label's binding (a jump through it is resolved in place); a global or weak
alias is named in the relocation, and a jump through a weak alias, or to a weak label, is
relocated, while one through a global alias of a weak label is resolved in place
(`obj/alias-local.s`, `obj/alias-global.s`, `obj/jump-alias.s`). A local alias of an undefined symbol
gives a relocation to that symbol with the alias's offset added (`obj/alias-undef.s`); an
alias of a common symbol is an error, as in GNU `as` (`err/alias-common.s`). A near jump whose local target is
more than 2 GiB away is an error. Alignment fill in code is GNU's NOP sequences, with one
`0x90` first after data (also after a data directive that writes no byte, `.skip 0` or
`.ascii ""`, as GNU does) and a jump over padding of 88 bytes or more. After the last line
a mergeable section is filled, as `.balign` would, to a multiple of the largest power of 2
that divides its entry size (8 for 24, 4 for 12, nothing for 3); its alignment does not
change (`obj/merge-pad.s`).

### Objects

Section order, symbol order, local commons, `.comment`, `.note.gnu.property` and the
omitted symbol table follow GNU `as` (D-142, "Objects"); so does leaving out an undefined
`.weak` symbol that nothing refers to, also with `.type` or a visibility (`obj/weak-unused.s`;
review of 2026-12-13). A `.L` or `..` symbol or numeric label that a relocation names gets its
place in the table at the first directive that names it, at the first `.set` or `=` with it
on either side (the new symbol, then its target), or else at that relocation; every other
symbol when it is first mentioned. In `.size f, .-g` the symbols of the expression count as
mentioned before `f` (`obj/temp-order.s`, `obj/temp-order2.s`, `obj/temp-undef.s`,
`obj/place-equ.s`, `obj/place-size.s`). A
`.set` alias takes the type and size its target has at that line, a function type before any
other; only an alias without an offset of a symbol that was still undefined takes them once
more at the end (`obj/alias-attrs.s`). The ELF definitions are
in `slopcc/elf.h`, which slopld and sloparc use too (§12),
slopas's additions are in `slopcc/aself.h` (`R_X86_64_16`, `R_X86_64_8`,
`R_X86_64_DTPOFF64` and the GNU property note constants).

**Against what `slopld` accepts (14h: §12, the linker and archiver, and its part of §7).** OS/ABI 0, ABI
version 0, flags 0, no program headers, no `SHT_REL`, groups or `.eh_frame`:
slopas meets these. slopld links thread-local objects since `079f02a5` ("Handoff"). Locals are never undefined or common (an undefined `.L` or `..` symbol is an
error; `.local` commons are allocated in `.bss`). Differences, recorded for the owners
(D-142 choices 7-9) and not changed on either side: `R_X86_64_8` and `R_X86_64_16`
(`.byte sym`, `.value sym`) are written, slopld accepts only `64`, `PC32`, `PLT32`,
`32`, `32S` and the thread-local `TPOFF32` and `GOTTPOFF`; alignments and `.comm` alignments up to 2^28 are accepted, slopld's limit
is 65,536; sections with other names or flags than slopld's whitelist are written; a
symbol whose value lies outside its section (`.set A, main2+1000`) is written, slopld
refuses it ("value outside its section"); relocations in a section slopld does not keep
(`.section .comment,"MS",@progbits,1` with `.quad main` gives `.rela.comment`) are
written, slopld refuses them. No Slopinux source and nothing slopcc emits produces any
of these (the last two found by the review of 2026-12-12, checked with slopld at
`ca13968c`).

### Command line

`-o FILE` (required) and one input file; `--64` is accepted and ignored. Standard
input is not read (`-` is refused); any other option is an error, including the
`-I DIR` and `--debug-prefix-map` that GCC's driver passes to `as` (D-142 choice 3). Exit status 0
success, 1 errors in the input or in reading or writing (diagnostics on standard error,
at most 20), 2 usage errors.

The output (D-142 choices 12-14): `-o` naming the input, by name or through a hard or
symbolic link, is refused before anything is read. Nothing is written, truncated or
removed when an error is found before writing starts, so an existing output file stays
as it was. A FIFO, device or directory as output is refused without opening it for
writing. A new file is created with mode 0666 less the umask; an existing regular file
keeps its mode and is truncated only when writing starts. If writing fails, a file
created in this run is removed; an existing file is left partly written, and the
message says so. Diagnostics write control bytes from the input as `\xNN` and are cut at
1,024 bytes with a marker, as slopld's (D-142 choice 17).

### Limits

| Limit | Value |
|---|---|
| input file | 64 MiB, a regular file |
| line | none beyond the input (the owners, 2026-12-13; before: 65,536 bytes) |
| sections | 4,000 |
| bytes of one section, and of all sections | 256 MiB |
| symbols (labels included) | 2,000,000 |
| expression nesting | 64 |
| chain of `.set` symbols | 64 |
| alignment | 2^28 |
| `.pushsection` without `.popsection` | 64 |
| relaxation | 400,000,000 item evaluations |
| memory | 1 GiB (one arena) |
| errors | 20, then assembly stops |
| operand text | none beyond the line |
| diagnostic | 1,024 bytes, then cut with a marker |

Each limit reached gives a located error (`tests/slopcc/as/err/`, and the generated
cases of `slopas-test`), except the memory limit. Memory grows with what the input
holds: arrays and byte buffers start small and double, and a section's bytes are copied
once for the layout and once into the object, so a section of the largest size (256
MiB) assembles, and 20,000 short strings or `.section` lines with flags take little
(`slopas-test` "memory" cases; before the review round each string and each section
took 64 KiB or more, and 14,000 `.ascii` lines reached the limit). Inputs that reach
several limits at once (a 64 MiB input of labels, many large sections) can still reach
the memory limit; that error names no line (D-142 choice 22). The buffers for one line
and one operand take the longest line of the input: a 1 MiB line of any kind assembles
in about 0.03 s and a 16 MiB one in 0.04-0.43 s (a name, a string, `.byte` and `.quad`
lists, a comment, `;`-separated statements, a long sum), and a 64 MiB input of one line
peaks at 270-400 MiB (`slopas-test` "long_line" cases; measured in the emulated
container). No other limit applies per line or per token: names, strings, value
lists and statements per line are stored in growing buffers, a statement has at most
three operands, expressions nest at most 64 deep (a long flat sum is not nesting), and
diagnostics are cut at 1,024 bytes.

### Tests

| Target | What |
|---|---|
| `slopas-test` | `tests/slopcc/test_slopas.py`, on `slopas` and `slopas-ubsan`: `tests/slopcc/as/encode.txt` (instructions with their exact bytes, written by hand from the manuals: every instruction class, operand size, register class including REX-only and high-byte registers, every addressing form and ModRM/SIB special case, immediate selection, x87, SSE); `as/rows.txt` (2,482 instances of all 427 table rows, in table order, with the bytes and `.note.gnu.property` bits GNU `as` 2.47 gave once: written by `tests/slopcc/slopas_rows_gen.py`, which builds a copy of slopas that reports the row it used, tries operand forms for every row, size and condition spelling and keeps those on which slopas and GNU agree; rerun it after a table change); `as/obj/*.s` (whole objects against dumps checked by hand or written once from GNU `as`: sections and flags, special section names, data and strings, alignment and NOP fill including long padding, symbols, `.set` aliases and visibility, every relocation kind, relaxation, its order and the jump range edges, numeric labels, operators at 64-bit edges, the property note, every instruction form of slopcc's floating-point code, undefined `.weak` symbols with and without references, section-like names that name no section, thread-local sections, symbols and relocations, `.pushsection`, numeric labels, `.` and aliases in mergeable and thread-local sections, the place of `.L` and `..` symbols in the symbol table, labels beginning with two dots, aliases of undefined symbols, type and size of aliases, `_GLOBAL_OFFSET_TABLE_` by name, calls to labels made global before and after them, jumps through aliases of weak labels, the fill at the end of mergeable sections, comments after every kind of operand; every case with a `.set` also runs with `=` in its place, against the same dump); `as/err/*.s` (every diagnostic with its exact text and line); generated limit cases; bounds (time ratios: a 100,000-jump chain against a 21,000-jump one; 20,000 jumps each spanning the next two; 200,000 section switches among 3,990 sections against one); inputs inside the limits that must not reach the memory limit (20,000 strings, 20,000 `.section` lines with flags, 3,990 sections, a 256 MiB section); operands with a 60,000-byte symbol name; lines of any length (`long_line`: the `longnames` shape with names of 65,527, 65,529, 70,000 bytes and 1 MiB, compared with GNU's object; lines at the edges of the old 65,536-byte limit; 1 MiB lines of a string, `.string`, `.byte` and `.quad` lists, a comment, `;`-separated statements and a long sum; one 64 MiB line that is the whole input; an input over 64 MiB still refused); the option parser; the output rules (`-o` naming the input by name, hard and symbolic link; a stale object kept; a FIFO and a directory refused; modes under umask 022, 000 and 077; a write failure through `RLIMIT_FSIZE` with a new and an existing file). With `SLOPAS_TEST_GAS=1` the encodings and objects are also checked against GNU `as` |
| `slopas-diff` | `tests/slopcc/slopas_diff.py`: `gcc -S` of every compile command of the build (as `slopcc-diff` finds them) and sloplibc's four `.S` files through `slopcc -E -P` (a fifth one fails the test until it is listed), each assembled by GNU `as` and `slopas`, objects compared with `tests/slopcc/as_elf.py`; also the code generator's run-test programs when `tests/slopcc/run/` exists. Reports files, instructions and bytes; exceptions only for deliberately refused constructs (none) |
| `slopas-fuzz` | `tests/slopcc/slopas_fuzz_gas.py`: 10,000 grammar-directed programs from the instruction table (every row with operands of its classes in every size it allows, every addressing form, immediates at the edges of their classes and symbolic ones, labels, jumps over random distances, calls, alignment with fill and maximum skip, data with symbols and differences, several sections, `.set` and `=` (with and without an offset, of labels in ordinary, mergeable and thread-local sections and of undefined symbols), mergeable sections that end inside an entry, comments after statements, `.comm`, `.local`, `.weak` (also undefined names nothing refers to, with and without `.type`), visibility, `%fs:`, `lock`, the relocation operators, `.tdata` and `.tbss`, `.pushsection`) assembled by both and compared; it reports and requires every table row and every addressing form used. Then `build/bin/slopas-fuzz` (`tests/slopcc/as-fuzz.c`, UBSan traps, slopas in-process with a 64 MiB arena): the object cases unchanged without error, then 12,000 generated inputs (near-valid programs, token soup with deep nesting, control bytes, NUL bytes and long lines, mutated cases); checked: success exactly when no error was reported, a well-formed ELF object, every diagnostic located and their number equal to the error count, under 20 s per input, every 97th input the same again, every 40th through the real binary with the same status, diagnostics and object |

Results (2026-12-12, `slopinux-dev:latest`, x86-64 emulated on the arm64 Mac):
- `slopas-test` PASS: 674 checks, 0 failures (15 s): 273 instruction lines of
  `encode.txt`, 12 object cases, 8 diagnostic files with 108 expected diagnostics,
  the generated limit cases and 15 option cases, each on `slopas` and `slopas-ubsan`.
  With `SLOPAS_TEST_GAS=1`, 971 checks, 0 failures: every hand-written encoding and
  object also agrees with GNU `as`. After the review round (head `d0468436`): 5,988
  checks, 0 failures (38 s with the build), with `rows.txt`, 26 object cases, the
  bound, memory, long-name and output-file cases. After the merge with `main` through
  14c (head `25981d4e`): 6,004 checks, 0 failures. With `fnstsw` (`c3c7f298`): 6,034
  checks, 0 failures. Without the line limit (`2b79f02f`): 6,090 checks, 0 failures (34 s).
  After the maintainer's review of 2026-12-13 (`3afb2191`, with `err/secname.s`,
  `err/secname-label.s`, `obj/weak-unused.s` and `obj/secname-never.s`): 6,106 checks, 0
  failures (36 s).
  With the thread features (2026-12-19): 6,862 checks, 0 failures with
  `SLOPAS_TEST_GAS=1` (40 s); with the fixes of their review, after the merge of 14c at
  `8f817d1e`: 6,468 checks, 6,962 with `SLOPAS_TEST_GAS=1`, 0 failures (34 s); with the
  fixes of the second round: 6,600 checks, 7,142 with `SLOPAS_TEST_GAS=1`, 0 failures;
  with assignments to `.` refused: 6,612 checks, 7,158 with `SLOPAS_TEST_GAS=1`, 0 failures.
- `slopas-diff` after the merge with `main` that brought threads (2026-12-19): before the
  thread features 616 inputs (614 `gcc -S` runs, 2 `.S` files), 37 of them refused; with
  them PASS, 618 inputs (614 `gcc -S` runs, the 4 `.S` files), all the same, 595,644
  instructions, 8,667,031 bytes (207 s); after the merge of 14c at `0a2ea394`: 619
  inputs, all the same, 599,851 instructions, 8,691,800 bytes (194 s); with the review
  fixes, after the merge of 14c at `8f817d1e`: 619 inputs, all the same, 601,053
  instructions, 8,698,203 bytes (270 s); with those of the second round: 619 inputs, all
  the same, 601,446 instructions, 8,701,211 bytes. After the merge of 14c at
  `1ff66870`, which brought assembly input for `slopcc -E` (D-214): 619 inputs, all the
  same, 602,125 instructions, 8,704,557 bytes, the four `.S` files all preprocessed by
  slopcc (until then `sigreturn.S` and `thread-start.S`, which write `$SLOP_SYS_clone`,
  went through GCC's preprocessor). After the merge of 14c at `ac94fe12` and with
  assignments to `.` refused: 622 inputs, all the same, 611,945 instructions, 8,769,595
  bytes. After the merge of 14c at `1fd09fcb`: 622 inputs, all the same, 611,964
  instructions, 8,769,758 bytes. After the merge of `main` with 14d (2026-12-20): 659
  inputs (636 `gcc -S` runs, the 4 `.S` files and, for the first time from the tree's own
  `slopcc -S`, 19 run-test assemblies), all the same, 699,688 instructions, 9,256,186
  bytes (172 s); with 14e as well: 670 inputs (640 `gcc -S` runs, the 4 `.S` files, 26
  run-test assemblies, the floating-point ones among them), all the same, 736,684
  instructions, 9,455,643 bytes (381 s); with the sources of `slopld` and `sloparc` (14h):
  699 inputs (669 `gcc -S` runs, the 4 `.S` files, 26 run-test assemblies), all the same,
  770,860 instructions, 9,629,177 bytes (588 s, beside other containers).
- `slopas-diff` PASS (70 s): 513 inputs (511 `gcc -S` runs, the 2 `.S` files), 513
  objects the same, 475,640 instructions, 8,062,922 bytes of section contents (after the
  merge of the final 14c head: 475,806 instructions, 8,063,626 bytes, 73 s). At
  `d0468436` (after the merge of 14c at `edd17e5d`): 515 inputs (513 `gcc -S` runs, the
  2 `.S` files), all the same, 481,296 instructions, 8,091,309 bytes (75 s). After the
  merge with `main` through 14c, at `a411367b`: 539 inputs, 8 refused (`rep bsfq` in
  `malloc.c`); at `25981d4e`, with `rep bsf` accepted: 539 inputs (537 `gcc -S` runs,
  the 2 `.S` files), all the same, 515,547 instructions, 8,263,402 bytes (63 s); at
  `c3c7f298` (with `fnstsw`): 539 inputs, all the same, 515,571 instructions, 8,263,542
  bytes; at `2b79f02f`: 539 inputs, all the same, 515,639 instructions, 8,263,696 bytes; at
  `3afb2191`: 539 inputs, all the same, 515,948 instructions, 8,265,278 bytes (241 s). With the 14i branch's run-test corpus and `slopcc` (`4314bf6b`, scratch copy):
  567 inputs (28 code generator programs), 565 the same, 639,951 instructions, 8,991,017
  bytes; the two others were the questions A and B of the handoff. After the owners'
  decision on A (no line limit, `f5bca6d2`): 567 inputs, 566 the same, 640,844
  instructions, 8,995,620 bytes; only `asm.c.in` still fails, on `leal 1(%ecx), %eax`
  (B, which the compiler will refuse). The
  counts are those of the build's own sources at the commit measured, so they change
  with every commit that changes a C source: the review's 475,657 instructions and
  8,062,996 bytes against 475,640 and 8,062,922 came from seven slopcc sources the 14c
  merge changed (`slopcc_dump.c`, `parse.c`, `sconst.c`, `sfloat.c`, `sinit.c`,
  `sstmt.c`, `stmt.c`); comparing the two runs' inputs source by source showed no
  difference from the checkout path. With the
  14d branch's run-test corpus (`SLOPAS_RUN_DIR`/`SLOPAS_RUN_SLOPCC` pointing at a
  scratch checkout of `origin/stage8-14d-slopcc-codegen` and its `slopcc`): 527 inputs
  (14 code generator programs), all the same, 528,147 instructions, 8,366,652 bytes.
- `slopas-fuzz` PASS (about 4 min): 10,000 of 10,000 programs the same as GNU `as`
  (6,119,679 bytes of code and data; all 418 non-branch table rows and the 3 branch rows,
  all 12 addressing forms); 12,000 UBSan inputs (951 accepted, 11,049 rejected; 124 run
  twice, 300 through the binary; peak arena 64 MiB, so the memory limit is reached). At
  `d0468436`: 10,000 of 10,000 the same (6,104,193 bytes), 418 of 418 rows, 12 of 12
  forms; 25 files and 12,000 inputs (946 accepted, 11,054 rejected) (83 s). At
  `25981d4e`: the same counts (202 s). At `c3c7f298`: 10,000 of 10,000 the same
  (6,075,978 bytes), 420 of 420 rows, 12 of 12 forms; 26 files and 12,000 inputs (915
  accepted, 11,085 rejected). At `2b79f02f`, with long names and lines in the generator:
  10,000 of 10,000 the same (45,267,828 bytes), 289 programs with a name over 65,535
  bytes and 323 with a longer line; 12,000 inputs (915 accepted, 11,085 rejected; peak
  arena 64 MiB, so the memory limit is still reached) (235 s). At `3afb2191`, with
  unreferenced `.weak` names in the generator: 10,000 of 10,000 the same (37,794,933
  bytes), 420 of 420 rows, 12 of 12 forms, 311 programs with a long name and 276 with a
  long line; 28 files and 12,000 inputs (937 accepted, 11,063 rejected; peak arena
  47,045,056 bytes, so this run did not reach the memory limit) (360 s). With the thread
  features (2026-12-19): 10,000 of 10,000 the same (40,311,842 bytes), 424 of 424 rows,
  17 of 17 forms; 31 files and 12,000 inputs (1,042 accepted, 10,958 rejected; peak
  arena 590,384 bytes) (361 s). With the review fixes and aliases with an offset in the
  generator: 10,000 of 10,000 the same (37,405,467 bytes), 424 of 424 rows, 17 of 17
  forms; 43 files and 12,000 inputs (944 accepted, 11,056 rejected; peak arena 491,776
  bytes) (336 s). With the second round's fixes, and `=`, comments and unfilled mergeable
  sections in the generator: 10,000 of 10,000 the same (44,558,529 bytes), 424 of 424
  rows, 17 of 17 forms; 50 files and 12,000 inputs (1,015 accepted, 10,985 rejected; peak
  arena 8,753,344 bytes).
- The generators of the second review round (random combinations of target, section, order,
  use and addend, and random sequences of symbol directives), and copies of them with more
  forms, with the final sources: 7,466 files and 15,800 programs; no object different from
  GNU `as`'s, none accepted that GNU `as` refuses.
- 14d's own suites with `AS` set to a wrapper that also assembles every file with
  `slopas` and compares the objects (14d branch at `18b1a2c1`, scratch checkout):
  `slopcc-run-test` (14 assemblies, 58,470 lines) and `slopcc-codegen-sources` (83 real
  sources, 110,094 lines): every object the same. `slopcc-codegen-fuzz` with 3,000 programs (seed 14, 30
  translation units, 19,379,516 lines of assembly): all 30 objects the same.
- Objects accepted by the linkers: sloplibc and libc-test built by GCC with `slopas` as
  its assembler (`gcc -B` with a wrapper that drops the `-I` and `--debug-prefix-map`
  options GCC's driver passes to `as`; 196 assemblies) and linked by GNU ld give the
  four libc-test executables byte for byte as with GNU `as`; slopld (14h branch at
  `ca13968c`, scratch build) links the same slopas-built objects and archives into
  executables identical to the ones it makes from GNU `as` objects, and they pass the
  ELF audit. libc-test itself does not run in the emulated container with any of these
  builds (GNU `as` with GNU ld included: the same 36 failures, exit status 139); CI
  runs it on x86-64.
- `-fanalyzer` with the `analyze.sh` flags is clean on the 10 slopas sources, `slopcc/arena.c`
  and `tests/slopcc/as-fuzz.c` (two findings in new code fixed first).
  At `d0468436`: clean on the 11 slopas sources (`slopcc/as*.c`, with `asopnd.c`) and
  `tests/slopcc/as-fuzz.c`.

### Mutation check

Fourteen deliberate bugs, each in a copy of `slopcc/` outside the tree, were built and
run against `slopas-test`, 2,000 programs of the GNU `as` comparison of `slopas-fuzz`
and the 513 `slopas-diff` inputs (2026-12-12):

| Mutant | slopas-test | GNU as fuzz (2,000) | slopas-diff (513) |
|---|---|---|---|
| REX.B not set for an `r8` base | caught after the fix below | 678 differ | 161 differ |
| REX.X not set for an `r8` index | caught after the fix below | 338 differ | 62 differ |
| `rbp`/`r13` base without `disp8` 0 | caught (`movq (%rbp), %rax`) | 563 differ | 299 differ |
| `r12` base without SIB | caught (`movq (%r12), %rax`) | 500 differ | 245 differ |
| imm8 range -128..128 | caught (`addl $128, %ecx`) | 73 differ | 45 differ |
| 16-bit immediates not wrapped before the imm8 test | caught after the fix below | 78 differ | 0 |
| short jump limit 126 | caught (`relax`, `relax-order`) | 1 differs | 64 differ |
| forward targets always moved by the stretch | caught after the fix below | 1 differs | 72 differ |
| PC-relative addend always -4 | caught (`relocs`) | 220 differ | 249 differ |
| `.weak` written as global | caught (`relocs`, `symbols`) | 2,000 differ | 0 |
| no `0x90` after data before NOP padding | caught (`align`, `align-long`) | 339 differ | 0 |
| jump over NOPs from 99 bytes | caught (`align-long`) | 78 differ | 0 |
| `lea` displacement relocated with `32S` | caught (`relocs`) | 4 differ | 0 |
| `xchg %eax,%eax` as `90` | caught (`encode.txt`) | 5 differ | 0 |

Four mutants passed the hand-written suite at first (all were caught by the generated
and differential tests). Each got a case that fails with it and passes without:
`movq (%r8), %rax`, `movl 4(%r8,%r8,2), %ecx`, `movq (%rax,%r8,8), %rdx`, `leaq
(%r9,%r8), %rsi`; `addw $65535, %cx`, `addw $65408, %cx`, `addw $65407, %cx`, `andl
$4294967295, %ecx`; and `obj/relax-align.s` (a jump whose target lies behind an
alignment that absorbs an earlier jump's growth). After that every mutant fails
`slopas-test`. The last three rows reintroduce the three bugs `slopas-fuzz` found in slopas itself
(GNU's jump over long padding, `xchg %eax,%eax`, `lea` relocations), which were
fixed with regression cases.

**Review round of 2026-12-12.** The independent review built 36 mutants of its own; nine
passed `slopas-test`, five of them every check (`slopas-test`, `slopas-diff`, 2,000
fuzz programs). Each got a case, and each now fails `slopas-test` (run with the
reviewer's mutant list on this branch, `slopas-test` without the timing parts):

| Mutant | Killed by |
|---|---|
| M05 `rep` written before `66` | `encode.txt`: `rep movsw` (`66 f3 a5`), `rep stosw` |
| M11 `jna` encoded as `ja` | `rows.txt`: every condition spelling of `jCC`, `setCC`, `cmovCC` |
| M15 `movzwq` without REX.W | `rows.txt`: `movzwq %cx, %rcx` |
| M16 short jumps only from -127 | `obj/edges.s`: backward jumps of exactly -128 (`eb 80`) and -129, forward 127 and 128 |
| M22 `%` computed as `/` | `obj/exprops.s`: the operators at 64-bit edges |
| M23 unary minus keeps the symbol's sign | `obj/edges.s`: `-(b - c)` before `c` is defined |
| M25 `.fill` writes 8 bytes of the value | `obj/fill.s`: `.fill 1, 8, -2` (`fe ff ff ff 00 00 00 00`) |
| M27 octal escapes of four digits | `obj/edges.s`: `"\1234"` is `S` then `4` |
| M32 a maximum skip equal to the alignment kept as a limit | equivalent: the maximum is read only in `align_size`, as `pad > max`, and the padding is always below the alignment, so a limit equal to it never applies |

Writing the case for M27 showed that GNU `as` reads up to three decimal digits after a
backslash as octal digits (`"\08"` is one byte 0x08); slopas wrote other bytes without
an error. It now refuses a digit 8 or 9 there (`err/octal.s`, D-142 choice 20).

**Own mutation pass of the review round.** Twenty-six mutants of the lines this round
changed, each built and run through `slopas-test`. N01-N17, N22-N24 and N26 failed it
at once; N12 (a block index off by one) makes slopas loop, which the run's per-binary
timeout counts. Four relaxation and size-check mutants passed every check and got
cases; N18 changes only how much work relaxation does, so the case for it is a time
bound:

| Mutant | Killed by |
|---|---|
| N01 `>>` arithmetic | `obj/exprops.s` |
| N02 every branch to a symbol PLT32 | `obj/branch-addend.s`, `obj/relocs.s` |
| N03 a local alias not treated as local | `obj/alias-local.s` |
| N04 a near local jump's range unchecked | `err/jumprange.s` |
| N05 `.tdata` accepted (as `"aw"`, still refused) | `err/sectypes.s` |
| N06 `M`/`S` accepted for any special name | `err/sectypes2.s` |
| N07 `-o` naming the input allowed | the `-o` refusal cases |
| N08 a failed write removes an existing file | the output-file cases |
| N09 a new object of mode 0644 | the mode case under umask 000 |
| N10 0x7f not escaped in a diagnostic | `err/escape.s` (a DEL byte) |
| N11 the section hash takes its first slot | the generated sections case |
| N12 a block index off by one | every case (slopas loops) |
| N13 a piece of bytes starts one byte off | `obj/data.s`, `obj/edges.s` and four more |
| N14 the XMM bit only from the row marker | `rows.txt`: 118 forms |
| N15 `jmpq` with a direct target accepted | `rows.txt`, `err/insn2.s` |
| N16 an unsigned 8-bit immediate takes negatives | `err/insn2.s` |
| N17 `.fill` value fits one bit more | `err/fill.s` |
| N18 the jump window 1 instead of 64 | `bound`: 20,000 jumps each spanning the next two (the mutant reaches the evaluation limit) |
| N19 a forward jump held back by an alignment not looked at again | `obj/relax-pending.s` |
| N20 an alignment after a changed item not evaluated again | `obj/relax-nextalign.s`, `obj/relax-backward.s`, `obj/relax-order.s`, `obj/relax-pending.s` |
| N21 the size check after relaxation ignores the other sections | `err/layout-size2.s` (an alignment after the item that crosses the limit) |
| N22 the octal 8/9 check misses the last digit | `err/octal.s` |
| N23 `.skip 0` not counted as data | `obj/align-empty.s` |
| N24 an empty write not counted as data | `obj/align-empty.s` |
| N25 a backward jump not evaluated again in the same pass | `obj/relax-backward.s` |
| N26 a local alias named in the relocation | `obj/alias-global.s`, `obj/alias-local.s` |

The cases for N19, N20 and N25 are random programs of the relaxation differential
generator on which the mutant and slopas differ, reduced line by line; GNU `as` gives
their expected bytes. Finding a fault of this kind needs the differential generator, not
a hand-written case: with 2,000 programs N19 differed on 44, N20 on 888 and N25 on 5.

**Thread features (2026-12-19).** Forty-one mutants of the new lines (prefix order, the
`lock` list and its destination, where each operator is accepted, symbol and operator
agreeing, `STT_TLS`, the flag `T`, `.pushsection`, the suffix `L`), each built and run
against the encoding, object and diagnostic cases: 40 fail at least one. The other one
removed a test that could never be false; the test is gone from the source.

**Review of the thread features (2026-12-19).** The independent review planted 31 bugs; five
that change the output passed every case. Each now fails one, run on this branch:

| Mutant | Killed by |
|---|---|
| the offset of a local thread-local alias added to the addend too | `obj/tls-alias.s`, `obj/merge-alias.s`, `obj/tls.s` |
| `_GLOBAL_OFFSET_TABLE_` created before the symbols of earlier list items | `obj/got-order.s` |
| `x@tpoff` accepted when only the alias `x` is a function | `err/tls-alias.s` |
| `%fs:x@dtpoff(…)` and `%fs:x@gottpoff(…)` not refused by the `%fs` check | `err/fsop.s` |
| the target of an alias written as well as the alias | `obj/tls-alias.s`, `obj/merge-alias.s` |

Thirty-one more mutants of the lines the fixes changed (the place of each kind of symbol, the
names of numeric labels, aliases of undefined and common symbols, section or label in a
mergeable section, `PLT32` there, `_GLOBAL_OFFSET_TABLE_`, type and size of aliases): all
fail at least one case. Two of them passed at first; `obj/temp-order2.s` (`.Leq = .Ln`)
and `obj/got-tls.s` are the cases for them. The two that drop a symbol a relocation needs
stop at the object writer's internal error.

**Second round of that review (2026-12-19).** Eight more planted bugs passed every case.
Each now fails one:

| Mutant | Killed by |
|---|---|
| numeric label 10 named `.L0…` | `obj/merge-numeric.s` (`10:`) |
| an alias of an alias of a label not known as a label | `obj/merge-alias.s` (`call aa`) |
| late type and size not taken through a chain of aliases | `obj/alias-attrs.s` (`far3`) |
| size 0 not replaced by the target's | `obj/alias-attrs.s` (`zero`) |
| a copied type conflicts with a later `.type` | `obj/alias-attrs.s` (`retyped`) |
| a copied size conflicts with a later `.size` | `obj/alias-attrs.s` (`retyped`) |
| an undefined `.L` symbol with a `.size` skipped | `err/size-undef.s` |
| a `.local` common symbol not told apart from other labels | `err/common.s` (`type4`) |

Forty-three mutants of the lines this round changed, and the earlier ones that still apply:
all fail at least one case. One of them passed at first (`.type x, @object` refused on a
common symbol); `obj/common-type.s` is the case for it.

### Handoff

- **Thread-local access and atomics for the code generator (14d-14f).** Local-exec, which
  a static executable can always use; each line is byte-identical to GNU `as`:

  | Access | Assembly | Relocation |
  |---|---|---|
  | load, store | `movl %fs:x@tpoff, %eax`, `movl %eax, %fs:x@tpoff` (also `%fs:x@tpoff+4`) | `TPOFF32` |
  | address | `movq %fs:0, %rax` then `leaq x@tpoff(%rax), %rax` (or `addq $x@tpoff, %rax`) | `TPOFF32` |
  | through an address | `movl (%rax), %ecx`: no `%fs:`, the address is complete | none |
  | definition | `.section .tdata,"awT",@progbits` or `.section .tbss,"awT",@nobits`, then `.align`, `.type x, @object`, `.size x, N`, the label and its data | |
  | exchange | `xchgl %eax, (%rcx)` (no `lock` needed) | |
  | fetch-and-add | `lock xaddl %eax, (%rcx)` (`%eax` then holds the old value) | |
  | compare-and-exchange | `lock cmpxchgl %edx, (%rcx)` (expected value in `%eax`, `ZF` set on success) | |
  | add, sub, and, or, xor without the old value | `lock addl $1, (%rcx)`, `lock orq %rax, (%rcx)` | |

  `lock` and its instruction are one statement (no `;` or new line between). All sizes
  `b w l q` are accepted. Do not write a thread-local symbol without an operator.
- **Thread-local storage and slopld (14h at `079f02a5`).** What slopld requires was checked
  on slopas's output and is what GNU `as` writes: `TPOFF32` and `GOTTPOFF` name the
  `STT_TLS` symbol itself, never the section symbol; undefined symbols used with an
  operator are `STT_TLS`; `@gottpoff` has addend -4 on a `movq` or `addq`; `.tdata*` is
  `PROGBITS` and `.tbss*` `NOBITS`, both with exactly the flags `awT`; the undefined
  `_GLOBAL_OFFSET_TABLE_` is there, and slopld ignores it when nothing refers to it.
  slopld refuses `R_X86_64_DTPOFF64` (only `tests/rust/optional-init.c` has it, which
  rustc's linker links).
- **For the code generator (14d-14f):** keep to the subset above; a new mnemonic or
  operand form needs a row in `slopcc/astab.c` (written from the manuals), a line in
  `tests/slopcc/as/encode.txt`, a run of `tests/slopcc/slopas_rows_gen.py` (it rewrites
  `tests/slopcc/as/rows.txt` with GNU's bytes and property bits for every row, and
  reports a row on which slopas and GNU disagree; mark the row `X87` when GNU sets that
  bit for it) and a `slopas-diff` run. The floating-point step (14e) asked on
  2026-12-12 for `movss`/`movsd` loads and stores with `%xmm0`-`%xmm7`, `addss` to
  `divsd`, `ucomiss`/`ucomisd`, `cvtsi2ssq`/`cvtsi2sdq`, `cvttss2siq`/`cvttsd2siq`,
  `cvtss2sd`/`cvtsd2ss`, `fldt flds fldl fildq fstpt fstps fstpl fistpq fnstcw fldcw`,
  `fadd fsub fmul fdiv %st(1), %st`, `fucomip %st(1), %st`, `fstp %st(0)`,
  `setp`/`setnp %cl`, `movzbl %cl, %ecx` and `movl $0..8, %eax`, each with every memory
  form of the contract: all were already in the table (from the `gcc -S` survey) in
  their general form, and all 366 forms give GNU's bytes and property bits
  (`obj/float-contract.s`). 14e's run-test corpus (16 assemblies, 69,062 lines, among
  them `float.s` with 1,167 x87 and SSE instructions) and 600 programs of its
  `slopcc-codegen-fuzz` (6 translation units, 5,388,188 lines) through the comparing
  `AS` wrapper, from a scratch copy of `origin/stage8-14e-slopcc-float` at `78cf774f`:
  every object the same as GNU `as`'s. What more floating-point rows would take:
  most (`cvtps2pd`, `cvtpd2ps`, `unpcklps`/`unpcklpd`, `cvtdq2pd`, `fucom(p)`,
  `fucompp`, `fcom(p)`, `fcompp`, `sahf`, `fisttp*`, the constants `fldpi`, `fldl2e`,
  …, `fprem`, `fscale`, `f2xm1`, `fyl2x`, `fpatan`, `fsin`, `fninit`, `fnclex`,
  `fldenv`, `fnstenv`) are one row each in the existing notation (operand classes `m`,
  `sti`, `st0`, `x`, `xm` or none; `+i` opcodes; `/n` extensions), plus the generator
  run, which also tells which of them GNU marks X87. Two need a small addition to the
  notation: the SSE compare pseudo-ops (`cmpltsd` and the like) a fixed predicate byte
  after the ModRM and displacement (`fnstsw %ax`, which needed a fixed `%ax` operand class,
  was added on 2026-12-13). Until 14d was merged (2026-12-20) the code
  generator's output was tested from a scratch checkout of the 14d branch (its
  `slopcc` built there): `slopas-diff` with
  `SLOPAS_RUN_DIR`/`SLOPAS_RUN_SLOPCC`, and 14d's `slopcc-run-test`,
  `slopcc-codegen-sources` and `slopcc-codegen-fuzz` with `AS` set to a wrapper that
  compares GNU `as` and `slopas` on every file. Since then
  `slopas-diff` includes the run-test programs by itself (`tests/slopcc/run/` exists)
  with the tree's own `slopcc`, so that part of the acceptance test runs in
  `make check`. The contract of 14d's §10 and its real output agreed
  on 2026-12-12 (every mnemonic, directive and register of the 83 compiled sources is
  in the contract; no index registers). Do not rely on `@PLT`, `.cfi_*`, `.loc`, `.L`
  symbols that stay undefined, values that do not fit their field, or a section's name
  as a symbol or label (D-142 choice 25; refer to a place in a section through a label
  of its own); `.balign` above 65,536 is accepted by slopas but not by slopld (D-142
  choice 8).
- **Against what slopcc emits on the later branches (2026-12-13).** Every assembly file of
  the 14i branch (`4314bf6b`: its 28 run-test programs and its `slopcc-codegen-sources`,
  347 runs) and of the 14k branch (`c5b932c2`: the assemblies of `slopcc-ubsan-test`, 34,
  and of `slopcc-ubsan-sources`, 321 sources plain and with `UBSAN_FLAGS`), 1,051 files and
  7,198,621 lines, went through slopas with every refused line blanked and retried, then
  compared with GNU `as` on the same stripped file: every object the same. Refused:
  `fnstsw -2(%rbp)` (`asm.c.in`, now accepted, both forms), and two constructs whose
  answer was with the owners: **A** lines over 65,536 bytes (`longnames.c.in`: 13 lines
  of up to 70,008 bytes with long symbol names; decided 2026-12-13: no line limit,
  accepted since `f5bca6d2`, and `longnames` now gives GNU's object) and **B** 32-bit
  address registers (`leal 1(%ecx), %eax` from an `__asm__` template in `asm.c.in`; GNU
  writes it with the `67` prefix; decided the same day: slopcc refuses them in
  `__asm__`, slopas stays as it is). The UBSan instrumentation adds only `ud2` and `jo .LBn` as new mnemonics
  (and many more of the existing compares, branches and moves); every `__asm__` template
  mnemonic of `asm.c.in` was also checked in more general operand forms against GNU.
- **Against 14f's output (2026-12-20, both in one tree).** `slopas-diff` takes slopcc's
  assembly of all run-test programs (35 sources), now with variadic functions, structures by
  value, `__int128`, `__asm__`, the atomic builtins and thread-locals in calls. Outside
  the suites, all assembly written by `slopcc-codegen-sources` (392 files), the ABI
  matrix, the units of `slopcc-float-consts` and the sloplibc members of
  `slopcc-libc-math` went through both assemblers: every object the same. The one file
  slopas refuses is the `choices` case of `slopcc-codegen-test`, for text its `__asm__`
  templates write literally: `pause`, `mfence` and a 32-bit address register, all outside
  slopas's subset (D-142); no Slopinux source has them.
- **For 14i (building sloplibc with slopcc's tools):** assemble with `$(SLOPAS) -o X.o
  X.s` (the `--64` GCC's driver passes is accepted); `.S` files go through `slopcc -E -P`
  with their `-I`/`-D` options first. The objects already equal GNU `as`'s, so the
  libraries built with them should be identical to today's apart from the
  string-table layout (names stored once, suffixes not merged).
- **For 14h/slopld (§12):** see "Against what `slopld` accepts" above; the three differences
  are open owners' questions (D-142).

## 12. The static linker `slopld` and the archiver `sloparc` (14h)

```
slopld [-static] [--wrap=SYMBOL]... [-Map=FILE] -o OUTPUT INPUT...
sloparc rcs ARCHIVE OBJECT...
```

`slopld` links ELF64 x86-64 relocatable objects and System V / GNU archives into a static
`ET_EXEC` executable with no `PT_INTERP`, no `PT_DYNAMIC` and no dynamic section; `-Map`
also writes the link map the ELF audit reads. `sloparc` makes an archive with a symbol
index from objects. Both are separate binaries (`build/bin/slopld`, `build/bin/sloparc`),
compiled and linked like every C component (static, sloplibc, ELF-audited), with UBSan
trap builds `slopld-ubsan` and `sloparc-ubsan`. Exit status: 0 success; 1 errors
(diagnostics `slopld: error: ...` on standard error, nothing written); 2 usage errors.
Decision D-141 (`docs/slopcc/DECISIONS.md`) records the design and the agent's choices
awaiting the owners (also listed in §8).

### Survey: what the build's links use (2026-12-12)

From `make -n -B` (a dry run, nothing executed) of every ELF-audit stamp and the
toolchain probe on the 14h branch, merged with the final 14c branch:

- **Link commands:** 68, each `$(CC) -static -no-pie -nostdlib -nostartfiles
  -nodefaultlibs -Wl,-Map=MAP -o OUT INPUTS`; two of them (slopsh's fault-injection
  tests) add `-Wl,--wrap=close,--wrap=sh_dup`. The options that concern the linker are
  `-static`, `-Map`, `--wrap` and `-o`, which slopld accepts (14i passes them to it
  directly); `-no-pie`, `-nostdlib`, `-nostartfiles` and `-nodefaultlibs` tell GCC to
  add no start files, libraries or PIE options. No linker script, no `-e`, no `-L`/`-l`,
  no `--gc-sections`, no `--start-group`. Inputs: 416 objects and 6 archives
  (`libsloplibc.a` and its debug, UBSan and UBSan-debug builds, 56 members and 385
  index entries each; `libslopcrypto.a` and its UBSan build, 22 members, 107 index
  entries, member names longer than 15 bytes, so a long-name table). In all, 684
  objects (archive members included), every one `ET_REL`, OS/ABI 0, from GCC or GNU
  `as`.
- **Relocations:** `R_X86_64_64` 111,902, `R_X86_64_PLT32` 41,074, `R_X86_64_32`
  30,617, `R_X86_64_PC32` 14,634, `R_X86_64_32S` 3,159; no other type. All in
  `SHT_RELA` sections.
- **Sections** (type, flags): `.text` (684) and `.text.*` (90: `.text.startup`,
  `.text.unlikely`) PROGBITS alloc+exec; `.rodata` (299) PROGBITS alloc; `.rodata.str1.*` and
  `.rodata.cst*` PROGBITS alloc+merge(+strings) (978); `.data` PROGBITS alloc+write and
  `.bss` NOBITS alloc+write (684 each, often empty); `.comment` PROGBITS merge+strings,
  not allocated (677); `.note.GNU-stack` PROGBITS, no flags (684); `.note.gnu.property`
  NOTE alloc (684; GNU `as` adds it to every object); `.symtab`, `.strtab`,
  `.shstrtab`; `.rela.*` (951). No groups (COMDAT), no TLS then, `.init_array`/`.ctors`,
  `.eh_frame` (the build uses `-fno-asynchronous-unwind-tables`), debug sections or
  compressed sections.
- **Symbols:** local untyped, object, function, section and file symbols; global
  undefined references (10,110) and global functions and objects defined in sections.
  No weak or common symbol, no absolute global, no hidden or protected visibility, no
  TLS symbol (then) or indirect function in the build. Weak and common symbols are implemented anyway
  (the sub-item asks for them), hidden visibility too (one rule: made local).
- **Archives:** the Makefile makes each of the 6 archives with `$(AR) rcs` after
  removing it; GNU ld reads them through their index; members are pulled by undefined
  references only.
- **Thread-local storage (added 2026-12-19, D-200):** sloplibc uses `_Thread_local`
  objects since `main`'s thread library. The build's 682 objects contain
  `.tbss` (NOBITS, 27) and `.tdata` (PROGBITS, 12), flags exactly alloc+write+tls,
  alignment up to 8192 (`libc-test`), no relocations inside them; `STT_TLS` symbols,
  local, global and undefined; `R_X86_64_TPOFF32` (350) and `R_X86_64_GOTTPOFF` (13, each a
  64-bit `mov` to a register with addend −4). No `R_X86_64_TPOFF64`, `TLSGD`, `TLSLD`,
  `DTPOFF32` or TLS descriptor. GNU `as` adds an undefined `_GLOBAL_OFFSET_TABLE_` to
  every object with a thread-local relocation; no relocation refers to it. 73 of the 74
  links (75 of 76 since 14c's merges that day, 78 of 79 since slopas came in) have a `PT_TLS` segment (all but the toolchain probe).

Everything listed is supported completely. Anything else is refused with a diagnostic
that names the file (and archive member), the section or symbol and the feature: other
relocation types, `SHT_REL`, groups, indirect functions, constructors and
destructors, unwind tables, debug sections, other notes, other allocated sections,
writable and executable sections, a stack note with any flag (an executable stack, or
other flags, each named), unsupported symbol bindings, types and section indexes.

### Inputs and symbol resolution

- Inputs are read in command-line order; an object is always linked, an archive member
  when the archive's index (read in index order) names a symbol that at that moment is
  either undefined and referenced by a non-weak reference, or common while the member
  defines it strongly (in a section or absolute; a member that defines it only weakly or
  as another common symbol is not linked for it). The index is scanned again only when
  linking a member adds a new undefined or common symbol to the symbol table (GNU ld's
  undefs-list rule): a new strong undefined reference, a strong undefined reference
  upgrading a weak one, or a common definition of a name new to the table. A common
  symbol that only replaces an existing weak undefined reference does not start another
  pass (issue #224); a strong undefined reference later does, and an entry examined
  after the common symbol exists links its member in the same pass. Archives before the
  current one are not scanned again. That is GNU ld's rule without `--start-group` as
  observed with GNU ld 2.47 (the common-symbol part case by case: a member defining the
  symbol in `.data`, in `.bss`, as absolute or smaller than the common symbol is linked,
  also from a later archive or in a rescan; a common or weak definition is not;
  `slopld-test` runs each case against GNU ld, including the weak-undefined-then-common
  case and its controls, reversed archive order, no weak reference and a later strong
  undefined or new common symbol). The build's link order relies on it (objects, then
  `libslopcrypto.a`, then `libsloplibc.a`), so slopld links the same members as GNU ld on
  every real link
  (`slopld-diff` compares the sets). An archive without an index is refused (sloparc
  and `ar rcs` always write one).
- The rescans are bounded (`ldscan.c`): the index entries are grouped by name, and an
  entry is examined again only after an object linked since its last examination made
  its name wanted; an entry that can never link its member again (the member is linked,
  or the name is common and the member does not define it strongly) is forgotten. The
  members linked and their order are those of scanning the whole index in each pass GNU
  ld starts (the bounded scan's 2026-12-12 check against the earlier full-scan code:
  23,000 random links of one to three archives with shuffled, repeated and false index
  entries, 10,133 of them successful, gave the same status, diagnostics, output and map;
  the issue #224 cases compare the members with GNU ld); the work is
  proportional to the index entries and the linked members' global symbols, not to the
  number of passes (a 30,000-member chain with 3,000,000 unwanted index entries links in
  seconds, and `slopld-test` allows 60; scanning the whole index in every pass makes
  9×10^10 entry visits there, about 5 minutes at the rate measured in the dev container,
  where 4×10^9 visits took 14.9 s).
- Resolution (the gABI's "Symbol Table" rules): a strong definition beats a weak one
  and a common symbol; two strong definitions are an error naming both objects; a
  common symbol beats a weak definition; common symbols of one name are one object with
  the larger size and the larger alignment, placed in `.bss` after the input `.bss`
  sections; between weak definitions the first wins. A reference left undefined is an
  error, a weak one too (the ELF audit allows no undefined symbol). When a strong
  definition replaces a common symbol, the output symbol gets the definition's size and
  type, even a size 0 and no type (GNU ld 2.47 keeps the common symbol's size and type
  when the definition has size 0; D-141).
- `--wrap=S`: an undefined reference to `S` resolves to `__wrap_S`, one to `__real_S`
  to `S`; definitions are not renamed.
- Hidden or internal visibility on any reference or definition makes the global symbol
  local in the output; protected visibility is kept in the output and resolved like
  default (a static link has no preemption).
- The entry point is `_start`, which must be defined in a `.text` input section, at an
  address inside the executable segment: a label after the segment's last byte is refused
  (D-141 item 43; GNU ld accepts it). There is no `-e`. slopld
  defines no symbols of its own (no `__bss_start`, `_edata`, `_end`; a reference to
  them is undefined). An undefined `_GLOBAL_OFFSET_TABLE_` is ignored, because GNU `as`
  adds one to every object with a thread-local relocation; a relocation that uses it is
  refused: there is no such table.
- A symbol is thread-local (`STT_TLS`) in every object that names it or in none;
  otherwise both objects are named in an error. A symbol defined in a section is
  `STT_TLS` exactly when the section is thread-local; an absolute or common thread-local
  symbol is refused.

### Output file

```
address 0x400000, file offset 0   ELF header, program headers  \ LOAD R
                                   .rodata                      /
next page                          .text                          LOAD R X
next page                          .tdata, .data, then .bss       LOAD R W (if one is not empty)
   over .tdata and what follows    .tdata, then .tbss             TLS R (if an input has either)
                                                                  GNU_STACK R W, align 16
after the loaded part              .symtab, .strtab, .shstrtab, section headers
```

Each input section goes into its output section (`.text*` → `.text`, `.rodata*` →
`.rodata`, `.tdata*` → `.tdata`, `.tbss*` → `.tbss`, `.data*` → `.data`, `.bss*` →
`.bss`) in link order, at its alignment;
mergeable sections are copied, not merged; nothing is garbage-collected. Each segment
starts on a page of its own in memory and in the file (file offset = address −
0x400000), so no page has two sets of permissions and none is writable and
executable; a segment's `p_align` is the page size or its largest section alignment if
larger. When `.data` is empty the RW segment holds only `.bss`: its file size is 0 and
its `p_offset` (address − 0x400000) may lie past the end of the file, which the ELF
specification allows for a segment without file bytes. An empty `.rodata`, `.text` or
`.data` that still has a section header (because a symbol is defined in it) gets the
file offset of the end of the loaded part if its own would lie past it, so every
section header points inside the file; `.bss` always gets a header when common symbols
exist, even of size 0. Every address stays below 2 GiB
(the small code model of the inputs). `.comment` and `.note.gnu.property` are dropped
(listed in the map); there is no `.note.gnu.build-id`, no `.comment` of slopld's own.

Section headers: the null one, `.rodata`, `.text`, `.tdata`, `.tbss`, `.data`, `.bss`
(those not empty, or holding a symbol; the thread-local ones when an input has them),
`.symtab`, `.strtab`, `.shstrtab`. The symbol table holds the null symbol; for each
linked object in link order its file symbols and its local function, object and
untyped symbols (section symbols are not copied, nor symbols of dropped sections); the
hidden globals, made local; then every global symbol in the order it was first seen,
with its type, binding (weak stays weak), size and output section. The same inputs and
options give the same bytes: nothing depends on time, user, host paths or hash order.

### Relocations

| Type | Field | Value | Checked |
|---|---|---|---|
| `R_X86_64_64` | 64 bits | S + A | — |
| `R_X86_64_PC32` | 32 bits | S + A − P | signed: −2^31 ≤ v < 2^31 |
| `R_X86_64_PLT32` | 32 bits | S + A − P (no PLT in a static link: L = S) | signed |
| `R_X86_64_32` | 32 bits | S + A | unsigned: v < 2^32 |
| `R_X86_64_32S` | 32 bits | S + A | signed |
| `R_X86_64_TPOFF32` | 32 bits | S + A − TP | signed |
| `R_X86_64_GOTTPOFF` | 32 bits | S − TP, in the rewritten instruction | signed |

TP is the thread pointer's place relative to the initial image (see "Thread-local
storage"). The last two need a thread-local symbol, the others any other symbol.

Values are computed modulo 2^64, as the psABI's address arithmetic does and as GNU ld
and lld do; a 32-bit field must hold the 64-bit result read as unsigned (`32`) or
signed (the others). A value that does not fit is an error naming the file, section,
offset, type and symbol, never truncated. The relocation's field must lie inside its
section, its symbol index inside the symbol table; a relocation against a symbol of a
dropped section (`.comment`, debug, …) is an error. Every other type is refused.

### Thread-local storage

Added 2026-12-19 (D-200; D-141 items 36 to 42), from the gABI, the psABI and "ELF Handling
For Thread-Local Storage", and compared with GNU ld 2.47 on every link of the build.

- **Segment.** `.tdata` starts the writable LOAD segment, so its bytes are loaded like
  any data. `.tbss` follows it at its alignment in the `PT_TLS` segment only: it takes no
  memory in the program and its addresses overlap those of `.data` and `.bss`. The
  segment starts at its alignment, the larger of the two sections'; `p_filesz` is
  `.tdata`'s size, `p_memsz` reaches the end of `.tbss`, the flags are R. With only `.tbss`
  there are no file bytes, and no writable LOAD segment if nothing else needs one.
- **Empty sections** count too, with their alignment, and here slopld differs from GNU ld
  2.47 (D-141 item 42; no link of the build has such a section). Measured on three links:

  | Input | slopld | GNU ld |
  |---|---|---|
  | `.tdata` empty, align 64; `.tbss` empty, align 16 | `PT_TLS` with file size 0, memory size 0, align 64 | no `PT_TLS` |
  | `.tdata` empty, align 8192; `.tbss` 4 bytes, align 256 | align 8192, symbol at TP − 0x2000 | align 256, TP − 0xf00 in the code |
  | `.tdata` 2 bytes; `.tbss` empty, align 256 | memory size 256, align 256 | memory size 2, align 256, the same offsets |

  slopld's offsets are those `static-tls.c` gives for its segment. In the second link GNU
  ld's are not: TP − 0xf00 lies outside the 0x100 bytes allocated for its segment.
- **Symbols.** The value of an `STT_TLS` symbol in the output is its offset in the segment.
  The link map shows its address in the initial image, as GNU ld's does.
- **Thread pointer.** x86-64 uses variant II: the block of the executable ends at the
  thread pointer, so TP = `p_vaddr` + `p_memsz` rounded up to `p_align`, and every offset
  is negative or, at the very end, 0. `sloplibc/src/static-tls.c` finds `PT_TLS` through
  `AT_PHDR`, rejects a second one, requires a power-of-two alignment, `p_vaddr` aligned to
  it, `p_filesz` ≤ `p_memsz` and the file bytes inside a readable LOAD segment at the matching
  offset, and copies the image to TP − (`p_memsz` rounded up). `check_tls` in
  `tests/slopcc/ld_diff.py` checks these conditions on every output of every suite.
- **`R_X86_64_TPOFF32`** (local-exec) may be in any instruction or datum:
  `mov %fs:x@tpoff, %eax`, `lea x@tpoff(%rax), %rax`, `add $x@tpoff, %rax`.
- **`R_X86_64_GOTTPOFF`** (initial-exec) would read the offset from a global offset table.
  A static link knows it, so the instruction is rewritten in place, to GNU ld's bytes:

  | Input | Output |
  |---|---|
  | `mov x@gottpoff(%rip), %reg` | `mov $x@tpoff, %reg` |
  | `add x@gottpoff(%rip), %reg` | `lea x@tpoff(%reg), %reg` |
  | `add x@gottpoff(%rip), %reg`, `%rsp` and `%r12` | `add $x@tpoff, %reg` |

  All are REX.W forms of seven bytes. Any other instruction, an addend other than −4,
  and the relocation in a section that is not executable (GNU ld refuses that too) is an
  error.
- **Refused:** `R_X86_64_TPOFF64`, `TLSGD`, `TLSLD`, `DTPOFF32`, `DTPOFF64`, `DTPMOD64`, the
  TLS descriptor types and the APX form of `GOTTPOFF`; a thread-local relocation against
  a section symbol or an ordinary symbol, any other relocation against a thread-local
  one; `.tdata` that is not PROGBITS or `.tbss` that is not NOBITS with exactly
  alloc+write+tls, the tls flag on any other section, relocations for `.tbss`.
  `tests/rust/optional-init.c` has an `R_X86_64_DTPOFF64` in data, but only `rustc` links
  that object (the opt-in `rust-std-guest`, D-167), never slopld (D-141 item 36).

### Link map

`-Map=FILE` (or `-Map FILE`) writes the map in the layout GNU ld uses, because
`scripts/elf-audit.py` reads it (ARCHITECTURE.md §4.1): the archive members linked, each
with the object and symbol that caused it; the dropped input sections; one `LOAD PATH`
line per input; then under each output section its input sections (address, size,
file or `ARCHIVE(MEMBER)`) each followed by the global symbols it defines. The audit
passes on every output of every test. Names are written as they are in the input.

### `sloparc`

`sloparc rcs ARCHIVE OBJECT...` — the one operation the build uses. The letters `r`,
`c`, `s` may come in any order, with or without `-`. Members are the objects in
command-line order, named by the last path component; the index (`/`) lists every
global or weak symbol an object defines (common ones included), in member order and
each member's symbol-table order; names longer than 15 bytes go into the long-name
table (`//`). An object whose global part has a symbol binding other than global or weak
(gABI reserved or OS-specific, 3 to 15) is refused, naming the symbol and the binding
(slopld refuses it too; GNU ar would index binding 10, GNU_UNIQUE, and leave the others
out). Every header has date 0, uid 0, gid 0 and mode 644, so the archive depends only
on the names and bytes of its inputs: on the build's objects it is byte-identical to
GNU `ar rcsD`. Left out: replacing or adding members of an existing archive (an
existing ARCHIVE is an error; the Makefile removes it first), every other operation
(`t`, `x`, `d`, `q`, `m`, `p`), modifiers, thin archives, BSD format and 64-bit
indexes. Inputs must be ELF64 x86-64 relocatable objects with distinct, non-empty
member names.

### Diagnostics, files and memory

Diagnostics about an input are `slopld: error: WHERE: MESSAGE` (`sloparc: error: …`),
WHERE being the file or `ARCHIVE(MEMBER)`, with the section, symbol, offset or
relocation concerned. The others have no WHERE because no single input is concerned:
those about the whole link (`the entry point _start is not defined`, `is not in
.text` or `at address 0x402000 is outside the executable segment (0x401000 to 0x401fff)`, `no code: the output's .text section would be empty`, `the output does not fit
below address 0x80000000`, `the output symbol table is too large`, sloparc's `the
symbol index would exceed …` and `the archive would exceed … bytes`, `more than 4096
input files`, `more than 256 --wrap options`, `--wrap=S given twice`, the memory limit,
`too many errors`); `multiple definition of S: in A and in B`, which names both inputs;
and those about reading or writing a file, which name it in the message (`cannot read
F: …`, `cannot write F: …`, `F already exists`, `cannot remove …`). Control bytes (below
0x20 and 0x7f) in a diagnostic or a usage message are written as `\xNN`, so a name
taken from an input or the command line can neither end the line nor drive a terminal
(found by `slopld-fuzz`: a mutated string table put a new-line into a symbol name). A
diagnostic longer than 1023 bytes (a long file name) is cut there and ends in `...
[cut at 1023 of N bytes]`. After 20 errors the tool stops.

Output (and map) are written only after a link without errors, created with mode 0777
(sloparc 0666) less the umask; an existing output is unlinked first (a symlink is
replaced, not followed). The output and the map may not be an input or each other:
slopld refuses, before it writes or unlinks anything, an output or map that names an
input file (by name, or as another name of the same file: `./x.o`, `dir/../x.o`, a hard
link, a symbolic link to it), and a map that names the output (`cannot write F: it is the
input G`, `cannot write F: it is also the output G`; GNU ld refuses an output that is an
input too). Writing is not atomic: the file is created under its final name and written
in place. If a write fails (a full disk, a file-size limit), the diagnostic names the
file and the partly written file is removed (`slopld-test` checks this under a
file-size limit); if the map cannot be written, the output is removed again; a failed
removal is reported (`cannot remove …`), never silent. If slopld or sloparc is killed
while writing, a partly written file is left under the final name, with the final mode
(0777 or 0666 less the umask) — an executable that may be truncated. GNU ld behaves the
same; writing to a temporary name and renaming it is the alternative (D-141, item 21).

**Limits** (each a diagnostic, each tested at the boundary): 4096 input files, 256
`--wrap` options, 65,536 objects linked (archive members included), 1,000,000 symbols
per object, section alignment 65,536, 64 MiB per input file, every address below
2 GiB, archives below 4 GiB (32-bit offsets). All memory comes from one arena capped
at 256 MiB (`TOOL_ARENA_LIMIT`; the inputs are read whole into it, and the output and
map are built in it), so a link needs at most that much plus the C library's
overhead. An archive's symbol index takes 16 bytes per entry when it is read and at
most 33 more for the bounded rescans (8 per entry when the names repeat), so an index
of several million entries reaches the arena limit before the 64 MiB file limit.

### Files

The tools live in `slopcc/` because they are commands of the compiler component (D-095
item 13; one SPAM package, 14n) and share its arena (`arena.c`). Each file has one job:

| File | Contents |
|---|---|
| `slopcc/elf.h` | ELF64 and x86-64 definitions (below), written from the gABI and psABI |
| `slopcc/tool.c`, `tool.h` | diagnostics, the capped arena, overflow-checked sizes, growing buffers, reading and writing whole files |
| `slopcc/elfobj.c`, `elfobj.h` | structural reading of a relocatable object: header, sections, symbols, relocation tables, every offset bounds-checked |
| `slopcc/arfile.h`, `arread.c`, `arwrite.c` | the archive format: reading (slopld), writing (sloparc) |
| `slopcc/ld.h` | slopld's data structures and limits |
| `slopcc/ldinput.c` | what slopld supports in an object; archive extraction |
| `slopcc/ldscan.c` | which archive index entries the archive rule examines, and in which order (bounded rescans) |
| `slopcc/ldsym.c` | the global symbol table, resolution, `--wrap` |
| `slopcc/ldlayout.c` | output sections, segments, addresses |
| `slopcc/ldreloc.c` | relocations with overflow checks |
| `slopcc/ldwrite.c` | the output file and its symbol table |
| `slopcc/ldmap.c` | the link map |
| `slopcc/ldlink.c`, `ldmain.c` | the whole link; slopld's command line (and the check that the output and the map are not inputs) |
| `slopcc/arcmain.c` | sloparc's command line |

**The ELF header and the assembler (14g, D-142).** `slopcc/elf.h` holds slopld's and
sloparc's ELF definitions. It defines no structs (no structure is overlaid on file
bytes): the sizes of the ELF header (64), program header (56), section header (64),
symbol (24) and `Elf64_Rela` (24); the `e_ident` indexes and values; the byte offset of
every field of the ELF header (`EH_*`), section header (`SH_*`), symbol (`ST_*`),
program header (`PH_*`) and RELA entry (`RA_*`); `ET_REL`, `ET_EXEC`, `EM_X86_64`; the
section types, flags, special section indexes, symbol bindings, types and visibilities;
`PT_LOAD`, `PT_TLS`, `PT_GNU_STACK`, `PF_X/W/R`; the seven relocation types; and the little-endian
accessors `elf_rd16/32/64` and `elf_wr16/32/64` (`static inline`). The assembler (§11)
includes the same file and keeps its own additions in `slopcc/aself.h` (`R_X86_64_16`,
`R_X86_64_8`, `R_X86_64_DTPOFF64` and the GNU property note constants). slopld refuses `R_X86_64_16` and `R_X86_64_8`; the assembler must
not emit them for the build's sources.

### Tests

| Target | What |
|---|---|
| `slopld-test` | `tests/slopcc/test_ld.py`: the 132 cases of `tests/slopcc/ld/*.cases` (`relocs` 15, `layout` 33, `symbols` 37, `policy` 19, `tls` 28; objects from GNU `as` and from `$(CC)` with the project's flags, C test data named `NAME.c.in`), each with its exact expected result (status and diagnostics, or entry point, every program and section header, symbols, values at labels, the whole map) — every relocation type at its boundaries and one past them, both directions, every symbol rule, archives (rescan, link order, weak references, common symbols against GNU ld's observed rule, common after a weak reference and its controls, an index entry for a linked member, a later entry in the same pass, members from sloparc and from GNU ar), size-0 common symbols and symbols in empty output sections, alignment after odd sizes, layout with and without each output section, alignment, the bss-only segment, `--wrap`, every refused feature; every successful link also passes the ELF audit, the relocation model of `slopld-diff` (1,586 relocations), `readelf -lSsW` without a warning, the layout check and a second link with the same bytes, and those with `--- run` run, as does the same link by GNU ld, with the same status and output (a result must not depend on an address: the two layouts differ); for those GNU ld's link must also, compared from the bytes without running, have linked the same archive members (the maps' lists) and defined the same global symbols (name, type, binding, size, undefined, absolute or in a section; GNU ld's `__bss_start`, `_edata`, `_end` and D-141 #32's common type and size apart). With thread-local storage GNU ld's link must also have the same `PT_TLS` sizes, alignment and symbol offsets and pass the relocation model itself, so the bytes of the rewritten instructions are GNU ld's (every register, both instructions). A GNU-linked program that cannot run in the environment (Rosetta refuses GNU ld's `.bss`-only writable segment: `bss-only`, `archive-common-member-common`, `archive-common-weak-definition`) is a counted `SKIP` line naming the case, and only CI compares its run. Generated: 227 malformed objects and 37 malformed archives (one per structural diagnostic of the readers, from `tests/slopcc/elfwrite.py`; also name offsets equal to the table size, an index offset inside a member, a stack note with other flags, control bytes in a name and the 0x1f/0x20 boundary), 57 command-line cases (also control bytes in a usage message), 27 file cases (missing, directory, FIFO, too large, unreadable, output directory missing, output is a directory, map failure removes the output, read-only output and symlink replaced, modes under umask 022, the memory limit, a diagnostic cut at 1023 bytes, a write failing under a file-size limit removes the output; the output or map naming an input or each other by name, `./`, `dir/..`, hard link and symlink, with every input left unchanged), 10 limit cases at and past each boundary (also the bounded rescans: a 30,000-member chain with 3,000,000 unwanted index entries within 60 s). Cases may be filtered with `SLOPLD_TEST_CASES` while working on them. All on `slopld` and `slopld-ubsan`, which must agree byte for byte (848 checks; as root 846 and 2 counted `SKIP`s, the unreadable-input case on each tool, since root reads a file of mode 0) |
| `slopld-diff` | `tests/slopcc/ld_diff.py`: every C link of the build (73 since the merge with `main` through 14c on 2026-12-13, 68 before; from `make -n -B` of every audit stamp; at least `MIN_LINKS`) linked by GNU ld with its recorded command and by slopld with the same inputs; both outputs pass the ELF audit; the same archive members and input sections; the same global symbols (but GNU ld's own `__bss_start`, `_edata`, `_end`) and local ones; every byte of every input section checked in both outputs against the psABI model for that output's layout (slopld: 277,860 relocations exact, 17,379,393 bytes; GNU ld: 125,002 exact, 152,858 checked by content where it merged strings); slopld's layout rules; 26 runs of harmless programs that only compute and print (`slophello`, the toolchain probe, the slopcrypto, ratelimit, slopnet-parser and resolver tests, `slopcc -E` and `slopcc --dump-types` of five sources, `slopcc-ubsan --dump-types` of the same) from both binaries with the same output and status. Under Rosetta the GNU-linked `slophello` (a bss-only segment) does not start, a counted `SKIP` line, so 25 runs are compared there; CI compares all 26. Since 2026-12-19 also the same `PT_TLS` (file size, size, alignment) and the same offset of every thread-local symbol in both outputs: 76 links (`slopbox-find-race-test` and `login-tty-survivor` came from `main` with the merges of 14c that day; `MIN_LINKS` was 76), 75 with a `PT_TLS`; since 2026-12-20, with 14d, 14e and 14g merged, 79 links (`slopas`, `slopas-ubsan` and `slopas-fuzz` are new; `MIN_LINKS` is 79), 78 with a `PT_TLS`, slopld 346,172 relocations exact, 19,947,370 bytes; GNU ld 177,316 exact, 168,856 by content. Every ELF-audit stamp is a prerequisite of the target in the Makefile, checked by the test: building them from inside the test raced with `make -j check`. What it proves: slopld places, resolves and relocates every real link as the psABI demands and as GNU ld does, and the outputs pass the audit and behave the same in those runs. What it does not prove: the whole component suites with slopld-linked binaries (14i, 14j) |
| `sloparc-test` | `tests/slopcc/test_arc.py`: the build's 6 archives (found from the Makefile's `$(AR) rcs` rules, 328 members on 2026-12-19; prerequisites of the target, checked by the test, which builds nothing itself) made again by sloparc on the same objects: byte-identical to `ar rcsD`; 5 hand-made archives (names of 15, 16 and more bytes, odd sizes, an object without symbols, weak, common and absolute symbols) byte-identical to `ar rcsD` and read back by `ar t`, `nm -s`, the independent reader `elfread.py`, GNU ld and slopld; a second run, other file times and modes give the same bytes; every header field constant; 28 diagnostic and usage cases with no archive left behind (also symbol bindings 3, 10 and 13, control bytes in usage messages). On `sloparc` and `sloparc-ubsan` (133 checks) |
| `slopld-fuzz` | `build/bin/slopld-fuzz` (`tests/slopcc/ld-fuzz.c`, UBSan traps, slopld's and sloparc's code in-process, 64 MiB arena): first an interface check (`ar_parse` must not read the byte after the size it is given, placed there on purpose); then 12,000 inputs — 9/20 generated links (one to five objects written from the gABI layouts with every section and symbol kind, one section in eight empty and one common symbol in eight of size 0, relocations of every supported type against every symbol kind with boundary addends, archives, `--wrap`; a third of them damaged in a header, section, symbol or relocation field or a byte), 7/20 mutated seeds (the build's `start.o`, `libsloplibc.a`, `libslopcrypto.a` and slopld's objects with byte-level mutations, linked after a generated object that refers to their symbols), 2/20 garbage, 2/20 archive round trips through `ar_build` and `ar_parse`. Checked: no crash, trap or hang (`timeout 900`, 20 s per input); success exactly without errors; every diagnostic line `slopld: error: …`; every accepted output a well-formed static executable (headers, page-aligned segments inside the file, none W+X, entry in RX, every section in a segment with its permissions, symbol table); every 97th input linked again gives the same bytes; archives read back with the same members and index and rebuilt identically. The first 400 accepted generated links are saved and `tests/slopcc/ld_fuzz_check.py` checks each against the relocation model and the layout rules, with `readelf` and the ELF audit. The generator has a fixed seed, so every run makes the same inputs and saves the same 400 links: a regression corpus, not a search that grows from run to run. On 2026-12-12 (fix round): 10,800 links (3,094 accepted), 3,726 archives (3,004 accepted), 0 failures (after the merge with `main` on 2026-12-13, whose larger sloplibc is among the seeds: 3,090 links accepted, the rest unchanged); 400 saved links, 8,219 relocations exact, 417,972 bytes compared. With the empty sections and size-0 commons it now finds the fix round's size-0 common bug when it is put back (44 failing inputs) and the review's mutant M30 (185); before, it found neither. Since 2026-12-19 the generator also makes `.tdata` and `.tbss`, thread-local symbols and the two thread-local relocations (with wrong symbols, instructions and addends in the links that may be wrong), and puts `_start` anywhere in the first `.text`, also at its end (refused when nothing follows): 10,800 links (3,021 accepted), 3,665 archives (2,992 accepted), 0 failures; 400 saved links (325 with a `PT_TLS`), 7,960 relocations exact, 493,469 bytes |

Every expected result in `tests/slopcc/ld/*.cases` was produced by slopld and then
checked by hand: addresses from the instruction sizes and alignments, relocation
values from S + A − P, table sizes counted, exit statuses from the programs.

### Mutation check

Deliberate bugs, one at a time in the working tree (never committed), each rebuilt and
run against the suites named (2026-12-12, dev container). 22 of 23 were caught; the
other is equivalent.

| Mutant (file) | Caught by |
|---|---|
| PC-relative value without − P (`ldreloc.c`) | `slopld-test` (programs crash, unlike their GNU-linked twins); `slopld-fuzz` (the model check of the saved links) |
| addend subtracted instead of added (`ldreloc.c`) | `slopld-test` |
| signed range check: upper bound one too high; lower bound one too low (`ldreloc.c`, two mutants) | `slopld-test` (`reloc-32s-too-large`, `reloc-32s`) |
| unsigned range check one too low (`ldreloc.c`) | `slopld-test` (`reloc-32`) |
| `R_X86_64_32S` range check removed (`ldreloc.c`) | `slopld-test` |
| relocation field bounds check off by one (`ldreloc.c`) | `slopld-test` (`reloc-field-outside`); not by `slopld-fuzz`: the one byte written past a section stays inside the output buffer, which UBSan does not see, and only undamaged links are saved for the model check |
| a weak reference pulls an archive member (`ldinput.c`) | `slopld-test` (`archive-weak-reference`) |
| the archive index is not scanned again (`ldinput.c`) | `slopld-test` (`c-program-with-sloplibc`), `slopld-diff` (real links fail with undefined symbols) |
| `.text` segment writable (`ldwrite.c`) | `slopld-test`; `slopld-fuzz` (every accepted link fails the W+X check) |
| data segment executable; stack executable (`ldwrite.c`, two mutants) | `slopld-test` |
| input section alignment ignored (`ldlayout.c`) | `slopld-test` (`layout`) |
| a weak definition replaces a strong one (`ldsym.c`) | `slopld-test` (`weak-and-strong`, `multiple-definition`) |
| two strong definitions accepted (`ldsym.c`) | `slopld-test` |
| common symbols take the smaller size; the smaller alignment (`ldsym.c`, two mutants) | `slopld-test` (`common-symbols`) |
| archive index count check off by one (`arread.c`) | `slopld-test` (malformed archive `index-count`); not by `slopld-fuzz` |
| section contents bounds check removed (`elfobj.c`) | `slopld-test` (malformed `contents`, `contents-wrap`); `slopld-fuzz` (the run ends in an error before its summary line) |
| sloparc indexes undefined symbols (`arwrite.c`) | `sloparc-test` (the build's archives differ from `ar rcsD`) |
| sloparc leaves weak symbols out of the index (`arwrite.c`) | `sloparc-test` (`symbol-kinds` differs from `ar rcsD`) |
| diagnostics do not escape 0x7f (`tool.c`) | `slopld-test` (`control-bytes`) |
| sloparc indexes local symbols (`arwrite.c`) | first claimed equivalent, which was **wrong**: the independent review showed that an OS/ABI-0 object with binding 10 (GNU_UNIQUE) tells them apart. Since the fix round sloparc refuses every binding but local, global and weak before it builds the index, which makes this mutant equivalent now (review mutant M23 below) |

`slopld-fuzz` was run on five of them (the PC-relative, field-bounds, `.text`-flags,
index-count and contents-bounds mutants) and caught three; `slopld-diff` was run on
the rescan mutant. The hand-written cases are what guards the boundaries; the fuzz run
guards against crashes, traps and malformed outputs.

**Fix round (2026-12-12, after the independent review).** The review ran 31 mutants of
its own; 10 survived (M6, M16, M17, M19, M20, M23, M24, M25, M30, M31). Each was applied
again to the code of the fix round (M31 in two forms, because the common-symbol rule it
mutated was rewritten) together with 8 mutants of the new bounded rescans, and run
against the suites named, stopping at the first failure:

| Mutant (file) | Killed by |
|---|---|
| M6: common symbols placed without their alignment (`ldlayout.c`) | `slopld-test` (`common-after-odd-bss`) |
| M16: section name offset check `>` for `>=` (`elfobj.c`) | `slopld-test` (malformed `secname-at-end`) |
| M17: symbol name offset check `>` for `>=` (`elfobj.c`) | `slopld-test` (malformed `symname-at-end`) |
| M19: odd member's padding check reads the byte after the archive (`arread.c`) | `slopld-fuzz` (the interface check `check_parse_bounds`: `ar_parse` is given a size one byte short of a buffer whose next byte is the missing new-line). `slopld-test` cannot see it: slopld's input buffers end in a byte `tool_read_file` reads but does not give to the parser, and UBSan does not check heap bounds |
| M20: an index offset inside a member resolved to the next member (`arread.c`) | `slopld-test` (malformed archive `index-offset-inside`) |
| M23: sloparc indexes every non-local binding (`arwrite.c`) | **equivalent now**: bindings other than global and weak are refused before the index is built (`sloparc-test`'s binding 3, 10 and 13 cases test the refusal) |
| M24: `u64_align` treats alignment 2 as 1 (`tool.c`) | `slopld-test` (`data-align-2`) |
| M25: byte 0x1f not escaped (`tool.c`) | `slopld-test` (malformed `control-bytes-boundary`: 0x1f escaped, 0x20 not) |
| M30: a symbol does not give its empty output section a header (`ldwrite.c`) | `slopld-test` (`symbols-in-empty-sections`) |
| M31a: a common symbol links any member indexed for it (`ldinput.c`) | `slopld-test` (`archive-common-member-common`) |
| M31b: a common symbol links no member (`ldinput.c`) | `slopld-test` (`archive-common`, against GNU ld's run) |
| S1: after linking at entry k, a name becomes due from entry k instead of k + 1 (`ldscan.c`) | **equivalent**: entry k's member is linked, so examining it again only forgets it |
| S2: due from entry k + 2 (`ldscan.c`) | `slopld-test` (`archive-later-entry-same-pass`) |
| S3: a name made wanted is not scanned again in the next pass (`ldscan.c`) | `slopld-test` (`c-program-with-sloplibc`) |
| S4: a name made wanted is not made due in the current pass (`ldscan.c`) | `slopld-test` (`archive-later-entry-same-pass`) |
| S5: an entry examined while its name is not wanted is forgotten (`ldinput.c`) | `slopld-test` (`c-program-with-sloplibc`) |
| S6: an entry whose member is linked ends its name's scan (`ldinput.c`) | `slopld-test` (`archive-common-entry-of-linked-member`) |
| S7: the heap's order reversed (`ldscan.c`) | `slopld-test` (`archive-link-order`) |
| S8: after forgetting slot j the group continues from j instead of j + 1 (`ldscan.c`) | **equivalent**: slot j is no longer live, so the search for the next live slot skips it |

S2, S4, S6 and S7 first survived all three of `slopld-test`, `slopld-fuzz` and
`slopld-diff` (nothing pinned the order of linked members, and no case had an index
entry for a member already linked); the last three cases above were added for them. A
one-off differential run against the earlier full-scan code (23,000 random links,
identical results; not a suite) checked the rescans as a whole.

Thread-local storage (2026-12-19): 39 mutants of the new code (the thread pointer's
rounding, the segment's start, alignment, size and offset, `.tbss` taking memory, every
register and opcode rule of the rewrite, the addend, every symbol and section check, the
symbol values, the `_GLOBAL_OFFSET_TABLE_` rule) against the `tls` and malformed-object
cases: 35 caught at once; three more by cases added for them (an instruction that would
begin before its section, empty `.tdata` and `.tbss` without symbols); one does not
change a link with thread-local storage (the page alignment of `.data` after an empty
`.tdata`, which already starts a page).

**Against what 14f's code generator and slopas produce (2026-12-20, all in one tree;
outside the suites).** The 31 run-test programs and the ABI matrix (slopcc's half with
GCC's, both ways, and both halves from slopcc), their slopcc objects assembled by slopas,
were linked by GNU ld and by slopld and put through every check of `slopld-diff`: 34 links,
all with a `PT_TLS`, nothing refused, 191,475 relocations exact, 21,079,860 bytes compared,
and the programs give the expected output and status from both linkers. libc-test
with sloplibc's maths compiled by slopcc, and in one build four test parts too, links the same way (2
links, 75,011 relocations; not run, it crashes under Rosetta). One
difference, in the symbol table only: for an object without a `STT_FILE` symbol GNU ld
writes one with the object's file name, slopld none. slopcc writes no `.file` line, so every
object of its own is such an object, where GCC's never are; check 3 of `slopld-diff`
reports it as a different local symbol as soon as the build links slopcc's objects (14i).

### Not done in 14h

- Linking with slopld in the build (14i swaps the tools; until then every binary is
  linked by GNU ld and slopld is tested against it).
- Rust links (out of scope for 14h).
- Merging of mergeable sections, `--gc-sections`, linker scripts, other options, shared
  objects and dynamic linking, and every feature listed as refused above.

## 13. Floating point (14e)

`float`, `double` and `long double` are compiled everywhere the integer types are:
objects of every storage duration (thread storage included, below), structure and union
members, arrays, pointers to them, every arithmetic, comparison, logical, conditional, assignment and compound
assignment operator, `++` and `--`, every conversion to and from every integer type and
`_Bool`, parameters and results (also of old-style definitions and of calls without a
prototype), static initializers, and the floating builtins of §5's table. Floating
constant expressions have their exact values. Design decision: D-143
(docs/slopcc/DECISIONS.md), with the agent's choices awaiting the owners.

### Formats and evaluation

`float` is IEEE 754 binary32, `double` binary64, `long double` the x87 80-bit extended
format (64-bit significand with an explicit integer bit, 10 bytes of value in 16 bytes
of storage, alignment 16). `float` and `double` are computed in SSE2 registers in their
own type (`FLT_EVAL_METHOD` 0, as GCC on x86-64); `long double` on the x87. The
x87 control word is left as the System V ABI sets it (64-bit precision, round to
nearest) except around a conversion to an integer (below).

### Constant expressions (`slopcc/sbig.c`, `slopcc/sfval.c`)

slopcc's own code uses no floating point (D-095), so floating values are computed with
integer arithmetic: a finite value is an exact `sig * 2^exp`, and each operation forms
its exact result as a ratio of big integers and rounds it once, to nearest with ties to
even (C17 F.8.4, as GCC folds). Decimal constants are converted exactly (long digit
strings included: at most 12,000 significant digits are kept, with a sticky digit for
the rest, which cannot change the rounding), and so are hexadecimal ones; `+ - * /`,
unary `-`, comparisons, `!`, `&&`, `||`, `?:`, casts and implicit conversions between
the floating types and from and to every integer type are folded. Subnormal results,
infinities and NaNs follow IEEE 754; NaNs follow GCC's folding (D-143 choice 2), so
static data is byte-identical to GCC's (`slopcc-float-consts`).

- A floating constant outside its type's range is an infinity (`1e400`, `1e39f`), and
  so is a constant expression that overflows; both are accepted as GCC accepts them
  (D-143 choice 1, the owners' open point).
- A conversion of a floating value to an integer type in a required constant expression
  is checked exactly against the type's range (6.3.1.4p1, 6.6p4): "floating value out of
  the range of the integer type in a constant expression" (`static int i = 1e300 + 0;`,
  `static char c = (char)1e3;`, `static int j = 1 ? 1e300 : 0;`). `2147483647.9` and
  `-2147483648.9` still fit `int`; a conversion to `_Bool` has no range
  (`(_Bool)-1e40` is 1, `(_Bool)1e-400` is 0).
- A floating condition decides which operand of `?:`, `&&` and `||` is evaluated, as an
  integer one does (`static int u = 0.0 && 1 / 0;` is valid, 0).
- The value is shown by `--dump-types` as `= 0x1.8p+1` (exact, hexadecimal), `inf`,
  `nan`, with a sign.
- `__builtin_huge_val`, `huge_valf`, `huge_vall`, `inf`, `inff`, `infl` are constant
  infinities, `__builtin_nan("")`, `nanf`, `nanl` constant quiet NaNs; a nonempty
  string (a payload) is refused as not supported yet (D-143 choice 3), and so is any
  argument that is not a plain string literal (`__builtin_nan(p)` where `p` is a
  variable or a cast of an empty string).

These remove three limits 14c left to 14e (§9 "Not done in 14c"; D-113).

### IR

The IR types `f32`, `f64` and `f80` join `i32` and `i64`; a floating vreg holds a value
of its type. In a function with an `f80` vreg every home is 16 bytes (integer vregs and
the scratch home included), elsewhere 8 bytes; a function that only copies `long double`
objects in memory has no `f80` vreg and keeps 8-byte homes. New instructions: `fdiv` (division; `add`,
`sub`, `mul`, `neg` take floating types too), `itof` (a signed `i64` to a floating type,
rounded to nearest), `ftoi` (a floating value to a signed `i64`, truncated toward zero),
`fconv` (between the floating types). A floating constant is `const` with its exact value
in hexadecimal, as `--dump-types` writes it (`v20:f80 = const 0x1p+1`). Comparisons on floating operands use `eq ne lt le gt ge` and
are false for unordered operands, except `ne`, which is true. Every other conversion is
built from these (`lexpr.c`):

- integer → floating: a narrower or 32-bit value is extended to 64 bits (signed or not by
  its type) and converted with `itof`; an `unsigned long` with the top bit set is
  converted as half its value with the lowest bit kept (so that the rounding of the half
  rounds the value) and doubled, or, for `long double`, converted as a negative value
  and 2^64 added (exact).
- floating → integer: `ftoi`, then `trunc` and `ext` to a narrower type; to `unsigned
  long`, a value from 2^63 on is reduced by 2^63 first and the top bit set again. A value
  out of the type's range is undefined (6.3.1.4p1); the processor's result follows (14k
  is to trap).
- floating → `_Bool`: `set ne` against 0.0 (a NaN is 1).
- A floating condition (`if (x)`, `!x`, `x && y`) is a `brcmp ne` against 0.0.
- `__builtin_isnan(x)` is `x != x`; `isinf`, `isfinite` and `isnormal` compare with the
  type's infinity, largest finite and smallest normal value; `signbit` stores the value
  in a frame slot and loads its top bit; each gives 0 or 1 (D-143 choice 5).
  `__builtin_fpclassify` evaluates its six arguments in order and picks one by a chain
  of these tests.

The hand-checked case is `tests/slopcc/codegen/ir-float.c.in` with its `.ir` file.

### Code generation

As in §10 every vreg lives in its home; floating values never stay in a register
between two IR instructions.

- **`float` and `double`:** `movss`/`movsd` from the first operand's home into `%xmm0`,
  the operation with the second operand's home as the source, `movss`/`movsd` back.
  Conversions: `cvtsi2ssq`/`cvtsi2sdq` from a home, `cvttss2siq`/`cvttsd2siq` into
  `%rax`, `cvtss2sd`/`cvtsd2ss`. Negation flips the sign bit with an integer `xor`
  (`-0.0`, infinities and NaNs included).
- **`long double`:** `fldt` the operands (the second first), the operation as `fOP
  %st(1), %st` (`%st(0) = a OP b`), `fstpt` to the result's home, `fstp %st(0)` to empty
  the stack. Loads and stores of a `long double` object between memory and a home go
  through the x87 too (`fldt M`, `fstpt M`, which move the 10 bytes unchanged; D-143
  choice 10); a copy from one vreg's home to another's moves its 16 bytes with two
  `movq` through `%rax`. Conversions:
  `fildq`, `flds`, `fldl`, `fstps`, `fstpl`. To an integer: the control word is saved
  with `fnstcw` in a scratch home, a copy with rounding toward zero loaded with `fldcw`,
  the value stored with `fistpq`, and the saved word loaded again (D-143 choice 6).
  Negation flips bit 15 of the sign and exponent word.
- **Comparisons:** `ucomiss`, `ucomisd` or `fucomip %st(1), %st` (quiet, D-143 choice
  4), with the operands of `<` and `<=` swapped so that every relation reads the carry
  and zero flags (`seta`, `setae`, `ja`, `jae`: false when unordered). `==` is `sete`
  and `setnp`, `!=` is `setne` or `setp`, combined with `andl`/`orl`; a branch on them
  tests the result.
- **Constants** are written into their home with integer moves of their bits
  (`movl`, `movq`, `movabsq`, and `movw` for a `long double`'s sign and exponent; D-143
  choice 9); there is no constant pool.

**Thread-local floating objects** (D-200) need no code of their own: every load and store
of a floating object takes the memory operand of §10, so a thread-local one is read and
written with `movl`/`movq` (`float`, `double`) or `fldt`/`fstpt` (`long double`) and the
operand `%fs:x@tpoff+N`, and its address is the same two instructions. Arithmetic reads
homes, never `%fs:` memory. A zero object, `-0.0` excepted, goes to `.tbss`. `_Atomic`
floating types are refused by the analysis (§9), so no floating access has a memory
order.

### Calling convention (System V ABI 3.2.3, floating scalars)

- `float` and `double` arguments go in `%xmm0`-`%xmm7` in order, independently of the
  integer registers; the ninth and later in 8-byte stack slots, in order with the integer
  arguments that do not fit in registers. `long double` arguments go on the stack in
  16 bytes aligned to 16 (class X87, passed in memory), copied there with two `movq`.
- Results: `float` and `double` in `%xmm0`, `long double` in `%st(0)` (the caller stores
  it with `fstpt`, so the x87 stack is empty again).
- A call through a type without a prototype sets `%al` to the number of vector
  registers used (0 to 8; D-143 choice 8) and passes `float` as `double`; an old-style
  definition with a `float` parameter receives a `double` and converts it (6.9.1p10).
- `tests/slopcc/run/floatabi.c.in` and `floatabi.gcc.c.in` check all of this with GCC
  in both directions: up to 20 mixed arguments, all eight vector registers and the
  stack, `long double` arguments around integer ones, results of each type, calls without
  a prototype and through pointers.

### What slopcc emits: the additions of 14e

These are added to §10 "What slopcc emits", which stays the contract with the
assembler; nothing else is new. `M` is any memory operand of §10.

**Registers.** `%xmm0`-`%xmm7`; the x87 stack registers `%st` (only as `%st`) and
`%st(0)`, `%st(1)`. `%cl` gains the uses below.

| Mnemonic | Operand forms |
|---|---|
| `movss`, `movsd` | `M, %xmmN` and `%xmmN, M`, `N` from 0 to 7 |
| `addss subss mulss divss addsd subsd mulsd divsd` | `M, %xmm0` |
| `ucomiss`, `ucomisd` | `M, %xmm0` |
| `cvtsi2ssq`, `cvtsi2sdq` | `M, %xmm0` (a 64-bit integer in memory) |
| `cvttss2siq`, `cvttsd2siq` | `M, %rax` |
| `cvtss2sd`, `cvtsd2ss` | `M, %xmm0` |
| `fldt flds fldl fildq` | `M` (load: 80-bit, 32-bit and 64-bit floating, 64-bit integer) |
| `fstpt fstps fstpl fistpq` | `M` (store and pop) |
| `fnstcw`, `fldcw` | `M` (a 16-bit control word) |
| `fadd fsub fmul fdiv` | `%st(1), %st` (`%st(0) = %st(0) OP %st(1)`: opcode `D8 C1`, `D8 E1`, `D8 C9`, `D8 F1`) |
| `fucomip` | `%st(1), %st` (`DF E9`) |
| `fstp` | `%st(0)` (`DD D8`) |
| `setp`, `setnp` | `%cl` |
| `movzbl` | also `%cl, %ecx` |
| `movl` | also `$N, %eax` with `N` from 0 to 8 (was `$0` only) |

The AT&T operand order of the non-commutative x87 forms is a known trap: GNU `as`
reverses `fsub`/`fsubr` and `fdiv`/`fdivr` when the destination is `%st(N)` with `N`
not 0, a form slopcc never emits; with destination `%st` the encoding is the plain one
given above. `fucomip` is spelled with the `p` (pop) suffix; the `fstp` that follows
empties the stack. Static data stays `.byte`, `.zero` and `.quad` (a floating
initializer is its bytes in `.byte`), so no directive is new.

### The border after 14e

The two 14e rows of §10 "The border" are gone; everything else there stands (14f's
rows now also cover floating values: a `double` passed to `printf` is a call to a
variadic function, a structure with `double` members passed by value is 14f's). New
refusals:

| WHAT | Refused where | Sub-item |
|---|---|---|
| `a NaN with a payload (__builtin_nan with a nonempty string; no Slopinux source uses one)` | `__builtin_nan("1")` and the like | none planned (D-143 choice 3) |
| `a non-string-literal argument to '__builtin_nan' (no Slopinux source uses one)` | `__builtin_nan(p)` and the like, including a cast of `""` to `const char *` | none planned (D-143) |

`_Complex` and `_Imaginary` stay refused by the parser ("not supported (an optional
feature of C17)"), and `__STDC_NO_COMPLEX__` is now defined as 1 (§4).

### Tests

| Suite | What it checks |
|---|---|
| `slopcc-float-consts` | `tests/slopcc/float_consts.py`: 100 generated translation units (seed 14) of static floating objects, about 112,000 values — halfway points between adjacent values of each type written exactly in decimal (up to 11,500 digits) and just above and below them, random decimal and hexadecimal constants of every exponent range, the extremes and overflow of each type (the top values also in hexadecimal with leading digits of 1 to 4 bits), random constant expressions of every operator, conversions and builtins; the first unit also has, for each type, two halfway points followed by 12,000 zeros and a 1, past the 12,000 significant digits slopcc keeps, so only the sticky digit rounds them up; the bytes of every object must equal GCC's (`gcc -O2`, MPFR) |
| `slopcc-run-test` | gains `float` (242 lines: arithmetic, rounding, subnormals, infinities, NaNs and their comparisons, every conversion at its boundaries, compound assignment, `++`/`--`, the builtins at the boundaries of each class, members, arrays, static initializers, `unsigned long` 0 and 2^63 converted at run time to each type, a function whose only vreg is a `long double` and one where it is the last vreg, and since 2026-12-19 the sign of 57 zero results of a constant and a converted 0, 19 for each type, stated in the test and not taken from GCC), `floatabi` with `floatabi.gcc.c.in` (59 lines, calls in both directions), `floatthreads` with `floatthreads.gcc.c.in` (2026-12-19, D-200: thread-local `float`, `double` and `long double` objects, arrays and structures, initialized, zero and `-0.0`, under every operator and conversion, defined by each compiler and used by the other, and three real threads with their own copies) and `libcfloat` (29 lines: sloplibc's `printf-float.c` and `time.c`, included as the second and third translation units, so the slopcc build runs slopcc's compilation of `slop_format_double` and `difftime` in place of libsloplibc.a's); every `.out` file was checked by hand |
| `slopcc-codegen-test` | gains `ir-float`, the refusals `nan-with-payload`, `nan-nonliteral` (issue #380) and `complex`, and an assembly check of `%al` before calls without a prototype (0, 1, 2, 8 and, through a pointer, 2 vector registers; no run test can see it) |
| `slopcc-codegen-fuzz` | generates floating code too (below); `codegen_fuzz_selftest.py` first checks with scripted results that a GCC `-O2` disagreement outside the known table fails and that a timed-out program fails its unit (issue #383) |
| `slopcc-sema-test`, `slopcc-sema-fuzz` | the floating constant expressions of 14c's cases now carry values; the GCC check knows the new message |

**The fuzzer's floating code** (`tests/slopcc/codegen_fuzz.py`, its docstring): each
program gets floating globals and a structure with floating members (a quarter of both
thread-local since 2026-12-19, from a random stream of their own), and functions taking
and returning `float`, `double` and `long double` (up to 12 parameters, so the stack is
used), with every operator, compound assignment, the builtins and conversions between
all types. It keeps the oracle sound under Annex F: a floating value reaches the output
only through a hash of its bits in which every NaN counts as one value (zeros keep their
sign); a division goes through a helper that skips a zero divisor; a conversion to an
integer type is guarded by a range test so that it is always defined; `signbit` is only
asked of a value that is not a NaN. **GCC 16.2.1 rewrites `0.0 - x` into `-x` even at
`-O0`** when `x` is converted from an integer, which gives `-0.0` for `x == +0.0` where
C17 F.9.2 and IEEE 754 require `+0.0` (slopcc gives `+0.0`; found by seed 7, program 1630;
confirmed from GCC's `-O0` assembly, an `xorpd` sign flip, for `float`, `double` and
`long double`, while `0.0 - x` with a `double` parameter is right). It does so also when
the zero is a constant expression (`-(double)-0.0L - k`, seen in the same program), and
it folds `0.0 + -x`, `-x - -0.0` and `0.0 + x * -1.0` with such an `x` the same way, at `-O0`
and `-O2` (found 2026-12-19 by seed 14, program 5702, `(0xfa.4e801fp9 < 2.0f) +
(-((double)x6))` with `x6` 0: GCC `-0.0`, slopcc `+0.0`, right for rounding to nearest; the
fold is in GCC's `-fdump-tree-original`). **The fuzzer gives GCC `-frounding-math`**, with
which it folds none of them (D-143 choice 13), and generates the forms like any other.
Measured on 57,371 expressions (a constant zero added to or subtracted from every
expression of up to two operators over a zero converted from an integer, in both orders,
and the expressions alone; the right sign computed outside GCC): GCC is wrong in 1,669 of
them at `-O0` and at `-O2`, and in none with the option. The forms are pinned for slopcc by
`run/float` ("zeros checked"), with the sign written in the test; it is the guard, as
random programs rarely meet them (a mutant making `0.0 + -x` into `-x` for a literal zero
fails `run/float` and passes 600 programs of seed 14). Until 2026-12-19 the
generator instead read such constants from volatile objects through helpers, which kept
slopcc from ever seeing them. Until the
second review round zeros were
hashed as one value and `signbit` was not asked of a zero, which hid every zero-sign
error: a mutant whose `double` negation of ±0 gives +0 passes 1,000 programs (seed 14)
with the old rules and fails 9 of their 10 units with the new ones. The NaN rule is
needed because IEEE 754 leaves the sign and payload of a NaN result open, and GCC's
`-O2` folds differently from the processor.

**GCC `-O2` disagreements.** When slopcc and GCC `-O2` differ, the fuzzer builds the
unit again with GCC `-O0 -fsanitize=undefined,float-cast-overflow
-fsanitize-undefined-trap-on-error` (only that build; plain `-O0` and `-O1` are not
built by the fuzzer). If that build traps or differs from slopcc, the unit fails. If it
agrees with slopcc in every line, each differing program must be in `KNOWN_GCC_O2`, a
table of (seed, program) pairs with what is known of each; any other program fails the
unit (D-143 choice 12). A sanitizer misses some undefined behaviour (unsequenced side
effects, uninitialised reads, aliasing), which `-O2` can expose while slopcc and `-O0`
agree, so a new disagreement has to be looked into before it is listed. What is known,
from this session's runs (GCC 16.2.1, the dev container: x86-64 code under Rosetta on an
arm64 Mac), from the independent review of the first round, and from a native x86_64
Linux run with the same GCC 16.2.1 (issue #225: 10,000 programs of seed 14 agree; neither
listed program differs):

| Program | Flags that remove it under Rosetta (others do not) | Verdict |
|---|---|---|
| seed 14 program 629 | `-O1`, `-O2 -fno-inline`; not `-fno-tree-vrp`, `-fno-thread-jumps` or both together, in its unit or alone | Rosetta-only x86 emulation effect, not a confirmed GCC fault: differs under Rosetta and agrees on native x86_64 with the same GCC 16.2.1. Under Rosetta the correct value is a NaN, derived by hand (review) and given by slopcc and GCC `-O0`; `-O2` gives a finite value. Listed as a Rosetta allowance until 2026-12-19 |
| seed 14 program 4570 | `-fno-thread-jumps`, `-fno-inline`; not `-fno-tree-vrp`. Differs only inside its unit of 100 programs | Rosetta-only x86 emulation effect, not a confirmed GCC fault: differs under Rosetta and agrees on native x86_64 with the same GCC 16.2.1; the value was not derived by hand. Listed as a Rosetta allowance until 2026-12-19 |
| seed 7 program 303 | `-fno-tree-vrp`, `-fno-thread-jumps`, `-fno-inline`; `-O1` | GCC bug, confirmed (review, and the reproducer below, from GCC's assembly, so not a Rosetta effect). It does not disagree with `-frounding-math` (above) and is not listed |

The first round's account was partly wrong and is corrected here: `-fno-thread-jumps`
does not remove program 629's disagreement under Rosetta (so GCC `-O2 -fno-tree-vrp
-fno-thread-jumps` as the oracle would not make seed 14 pass); program 303's wrong code
is on the path that runs, not on a branch never taken (its output differs, so the wrong
code ran); a small reproducer exists; and the statement that CI's seed 14 run fails
without the check build was never seen in CI (the only CI run of this branch so far
stopped earlier, at `slopcc-sema-fuzz`): it is an expectation from local runs under
Rosetta, where 10,000 programs of seed 14 give the two listed disagreements, while a
native x86_64 run with the same GCC gives none (issue #225). The reproducer, written in
this session from the review's description of program 303:

```c
long double a = 3.0L;
int sink;
__attribute__((noipa)) double f(unsigned n)
{
    long double v = (a + __builtin_huge_vall()) * n;   /* n == 0: inf * 0 is a NaN */
    if (v > -1.0L) sink = 1;
    double r = a;
    if (r != r)
        return 1;
    return r;
}
int main(void) { return f(0) > 0.0; }
```

`gcc -std=c17` exits with 1 at `-O0`, `-O1` and `-O2 -fno-tree-vrp` (or
`-fno-thread-jumps`), and with 0 at `-O2` (`-O2 -fno-inline` too). In the `-O2` assembly
the edge on which `v > -1.0L` is false, the one taken since `v` is a NaN, returns the
constant `0xfff0000000000000` (minus infinity) whenever `r` is not a NaN: GCC treats the
false edge as `v <= -1`, forgetting the unordered case. A failing unit is reproduced with
`python3 tests/slopcc/codegen_fuzz.py PROGRAMS SEED`, which writes it to
`build/test/slopcc/codegen-fuzz/`. All of this was seen without `-frounding-math`. With it
(2026-12-19, under Rosetta) all 10,000 programs of seed 14 agree, 629 and 4570 among them,
and so does program 303's unit. So the two entries were taken out of `KNOWN_GCC_O2` and
the table is empty: any disagreement with GCC fails its unit. The check build and the
table stay, because the next disagreement has to be told apart the same way (slopcc's
fault, the generator's, GCC's or the emulator's), and one that is shown not to be slopcc's
needs an entry that names the program, not a weaker comparison for all of them.

**Mutation check** (2026-12-12): eighteen deliberate bugs, each built and run against
`slopcc-float-consts`, `slopcc-run-test` and `slopcc-codegen-test` (then
`slopcc-sema-test` and 300 fuzz programs if none caught it). Every bug that builds is
caught:

| Mutation | Caught by |
|---|---|
| exact rounding ties away from zero instead of to even (`sfval.c`) | float-consts |
| half the smallest subnormal flushed to zero | float-consts, run-test |
| the NaN of `0 * inf` always positive | float-consts |
| the negative range boundary of a floating to integer conversion off by one | sema-test |
| `<` and `<=` not swapped, so an unordered compare reads as true | run-test |
| `==` ignoring the parity flag (`NaN == NaN` true) | run-test |
| `unsigned long` to `float`/`double` halved without keeping the low bit | run-test, codegen-test |
| floating to `unsigned long` above 2^63 losing the top bit | run-test |
| `long double` to integer rounding down instead of truncating | run-test |
| a `long double` stack argument not aligned to 16 | run-test (`floatabi`) |
| `long double` negation flipping the wrong bit | run-test |
| an old-style `float` parameter read as a `float` | run-test (`floatabi`) |
| `long double` operands of `fsub`/`fdiv` reversed | run-test |
| a `long double` static initializer losing its sign and exponent | float-consts, run-test, codegen-test |
| `isnormal` excluding the smallest normal value | run-test (after the boundary checks were added; it survived every suite before) |
| only seven SSE argument registers | run-test (`floatabi`) |
| decimal constants rounded from 20 digits | float-consts |
| `==`/`!=` parity handling removed entirely | did not build (`-Werror`: an unused parameter); replaced by the `==` row above |

The surviving `isnormal` mutation led to the class-boundary checks in `run/float.c.in`,
which then found the hexadecimal `long double` bug of §7.

**The review's surviving mutants** (second round, 2026-12-13), each applied to a copy of
the tree with slopcc rebuilt from scratch, now caught:

| Mutation | Caught by |
|---|---|
| G9: the 16-byte home stride skips the last vreg, so a lone `long double` vreg gets an 8-byte home and `fstpt -8(%rbp)` overwrites the saved `%rbp` | run-test (`float`: the slopcc build dies with SIGSEGV) |
| C4: the sticky digit of a constant longer than 12,000 digits is 0 | float-consts (6 values, one per new constant) |
| G10: `%al` one less than the vector registers used | codegen-test (the `%al` check) |
| G1: `unsigned long` 0 to `long double` takes the "add 2^64" path | run-test (`float`, `ull2l0`; before, only the fuzzer) |
| Z1: the `double` negation of ±0 gives +0 | codegen-fuzz (9 of 10 units of 1,000 programs, seed 14; with the old zero rules all 10 passed) |

## 14. Variadic functions, structures by value, the rest of the ABI, `__int128`, builtins and `__asm__` (14f)

What 14d and 14e left to 14f is compiled: variadic function definitions and calls,
structures and unions passed and returned by value (both sides of a call, with
GCC-compiled code in both directions), every remaining part of the System V x86-64
calling convention, `__int128` and `unsigned __int128` everywhere the other integer
types work, every `__builtin_*` the sources use, and the `__asm__` statements of the
sources. Design decision: D-144 (docs/slopcc/DECISIONS.md), with the agent's choices
awaiting the owners. No real source is refused any more (below, "Real sources").

### Structures and unions by value (System V ABI 3.2.3)

`slopcc/abi.c` classifies a structure or union: larger than 16 bytes, or with a scalar
at an offset in the whole argument that is not a multiple of its alignment (a `packed`
structure, or one nested at any depth), it is MEMORY; a nested structure may itself be
misaligned for its type as long as its scalars are not. Otherwise each eightbyte starts as
NO_CLASS and every scalar member (of nested structures, unions and array elements at
their offsets) merges into the eightbytes it covers: integers, pointers, enums and bit-fields INTEGER, `float` and `double` SSE,
`long double` X87 and X87UP, `__int128` two INTEGER. The merge rules and the post-merger
cleanup are the ABI's (an X87UP not preceded by X87 makes the whole MEMORY). For arrays,
some bit-fields and the cleanup of nested unions slopcc does what GCC does, which is not
quite the ABI's text (D-144 choice 12). Arguments, named or variadic, parameters, `va_arg`
and results all use this one classification. A
structure aligned to more than 16 bytes is refused (no source has one).

- **Arguments.** An aggregate of INTEGER and SSE eightbytes goes in the next general
  and vector registers if all of them are free, else whole on the stack (the later
  arguments may still take registers). The value is copied first into a frame slot of
  its size rounded up to eightbytes and loaded from there with `movq` and `movsd`. A
  MEMORY aggregate (and an X87 one) is copied by the call sequence, after every argument
  has been evaluated, to its stack slot with `rep movsb` (`leaq N(%rsp), %rdi`); slots of
  16-aligned aggregates are aligned to 16. If a later argument may change an object (it
  contains a call, an assignment, `++`, anything but names, constants and other
  operators), the aggregate is copied to a frame slot of its own as soon as it is
  evaluated, and the call sequence copies from there: `f(x = mk(1), g())` passes the
  value assigned even if `g` changes `x` (C17 6.5.16p3, 6.5.2.2p4; the owners' decision of
  2026-12-19, D-144 choice 7). A call's result needs no such copy: it is a temporary
  already. GCC 16.2.1 copies late: with the arguments the other way round,
  `h(g(), x = mk(2))`, it passes what `g` stored (`run/argvalue` states both).
  D-221 also protects the value in `arr[g()] = (x = mk(5))` and the array
  member in `(x = mk(6)).a[g() - 1]` when `g` overwrites `x`.
- **Parameters.** A register aggregate is stored from its registers into its parameter
  slot; one that the caller put on the stack is copied from there; a MEMORY parameter
  is used where the caller put it (`incoming parameter N` in the IR dump) and never
  copied.
- **Results.** INTEGER and SSE eightbytes come back in `%rax`/`%rdx` and
  `%xmm0`/`%xmm1` in the order of their classes (an SSE-then-INTEGER structure uses
  `%xmm0` and `%rax`); a structure whose only member is a `long double` comes back in
  `%st(0)`; a MEMORY result goes through the hidden pointer: the caller passes the
  address of a temporary in `%rdi` (hidden argument 0), the callee copies its value
  there and returns the address in `%rax`. The temporary is always a fresh slot, so
  `s = f(s)` and a callee that reads the destination through a pointer see the old
  value (`run/structval`).
- Copies stay inline (the owners' decision of D-140: no `memcpy` call by the compiler).
  Since the review round, a copy of a constant size up to 16 bytes (a structure
  assignment or initialization, the copy of a register-class argument into its slot, a
  register-class result, a constant-size `__builtin_memcpy`; a MEMORY argument's copy
  to the stack stays `rep movsb`) is loads and stores of 8, 4, 2 and 1 bytes through `%rax` at
  increasing offsets, the source address in `%rcx` and the destination's in `%rdi`;
  larger copies, sizes known only at run time and every copy from or to a volatile
  structure (D-140 choice 17) stay `rep movsb` (D-144 choice 15). An exact overlap (a
  structure assigned to itself) copies each byte onto itself.

### Variadic functions (System V ABI 3.5.7)

- **Calls.** The arguments after `...` are promoted (`float` to `double`, narrow
  integers to `int`) and passed like named ones, structures included; `%al` gets the
  number of vector registers used (`movl $N, %eax`, 0 to 8), for a call to a variadic
  function as for one without a prototype.
- **Definitions.** The prologue of a variadic function stores `%rdi`-`%r9` and
  `%xmm0`-`%xmm7` (`movsd`, 8 bytes each) into a 176-byte register save area in the
  frame, always, without testing `%al` (D-144 choice 9). `va_start` sets `gp_offset`
  to 8 times the general registers the named parameters took, `fp_offset` to 48 plus
  16 times the vector ones, `overflow_arg_area` to the first stack argument after the
  named ones and `reg_save_area` to the area (`va_list` is the ABI's 24-byte
  structure, an array of one).
- **`va_arg`** reads a scalar or an aggregate from the save area if all the registers
  its class needs are left (`gp_offset` up to 48, `fp_offset` up to 176), copying an
  aggregate that mixes classes eightbyte by eightbyte into a temporary; otherwise, and
  for `long double`, MEMORY aggregates and `__int128` without two general registers
  left, from the overflow area (aligned to 16 for types aligned to 16). `va_copy`
  copies the 24 bytes; `va_end` does nothing.

### The rest of the ABI

- `_Bool`, `char` and `short` arguments and results: as in 14d (§10 "Calling
  convention"); in structures they are bytes of their eightbyte.
- `__int128` arguments take two general registers (low half first), or 16 bytes on
  the stack aligned to 16 if fewer than two are left; results come back in
  `%rax`/`%rdx`. `long double` as in 14e.
- More arguments than registers, structures and scalars mixed in any order, the stack
  aligned to 16 at every call, calls through function pointers that return structures:
  all in the ABI matrix (below).

### `__int128`

The IR type `i128` (16-byte homes, aligned to 16) is only moved as a whole: loads,
stores, copies, parameters, arguments and results. Every operation on it is lowered at
once, in `slopcc/l128.c`, to 64-bit operations on its halves (`trunc` and `hi` take a
value apart, `pair` puts it together):

- `+` and `-` with the carry (`set ult`), `*` with the new 64 x 64 -> 128 instruction
  `umulw` (`mulq`) plus the two cross products, `& | ^ ~`, unary `-`;
- shifts: the count reduced modulo 128 (D-144 choice 21), then three cases (0, below
  64, 64 and above);
  `>>` of a signed value is arithmetic;
- comparisons: equality by `xor` and `or` of the halves, order by the high halves
  (signed or not) and then the low halves unsigned; a value as a condition is compared
  with 0; a `switch` on an `__int128` takes every case label's full 128-bit value from
  the analysis and sorts and compares on all 128 bits (fixed in the review round: the
  labels had gone through 64 bits);
- `/` and `%`: a 64-bit `div` when the divisor and the high half of the dividend allow
  it, otherwise restoring long division in 128 steps; signed ones on the magnitudes,
  with the sign applied after; a zero divisor always takes the 64-bit path, whatever
  the dividend, and divides by zero in `div` (SIGFPE, like the other integer types;
  D-144 choice 22, `run/int128` checks all three cases). No helper function is called
  (D-144 choice 1);
- conversions to and from every integer type (sign or zero extension, truncation);
  to `float`, `double` and `long double` by rounding the magnitude to 24, 53 or 64 bits
  to nearest with ties to even in integer arithmetic, converting that exactly and
  scaling by a power of two built in a frame slot; from them by truncating `x * 2^-64`
  for the high half and the rest for the low half (D-144 choice 2);
- static initializers write all 16 bytes; `__int128` members, arrays and automatic
  objects are no longer refused.

A 128-bit shift branches on its count (two conditional jumps, also for a constant
count: 12 in `fe25519_mul` for its six `u128 >> 51`, none in GCC's code), and division
and the floating conversions branch on their operands; nothing in slopcc's output is
constant-time. Recorded in D-144 as a known property with the open question for the
owners (leave it, fold constant counts, or a branch-free shift with existing forms).

### Builtins

| Builtin | Code |
|---|---|
| `__builtin_clz`, `clzl`, `clzll` | `bsrl`/`bsrq`, then `xor` with 31 or 63; undefined for 0, as C leaves it (D-144 choice 6) |
| `__builtin_ctz`, `ctzl`, `ctzll` | `bsfl`/`bsfq`; undefined for 0 |
| `__builtin_bswap16`, `bswap32`, `bswap64` | `bswapl` (and a shift right by 16 for `bswap16`), `bswapq` |
| `__builtin_add_overflow`, `sub_overflow`, `mul_overflow` | the exact result as a sign and a 128-bit magnitude (a 128-bit sum, or the product of the magnitudes by `umulw`), stored modulo 2^N, and whether it fits the result's type; any combination of signed and unsigned operands and results up to 64 bits; 128-bit operands or results refused (D-144 choice 3) |
| `__builtin_memcpy` | a constant size up to 16: loads and stores as for a small structure copy (IR `copymem`, D-144 choice 15); otherwise an inline `rep movsb` (IR `copyn`); returns the destination; no call (D-144 choice 4) |
| `__builtin_unreachable` | nothing (D-144 choice 5; 14k is to make it trap) |
| `__builtin_trap` | `ud2` (the process gets SIGILL); code after it is still generated (D-144 choice 26) |
| `__builtin_thread_pointer` | `movq %fs:0, %rax`: the word at the thread pointer holds its own address (psABI, "Thread-Local Storage") |
| the six `__atomic_*` builtins | below, "Atomic builtins" |
| `__builtin_va_start`, `va_arg`, `va_copy`, `va_end` | above |
| `__builtin_offsetof` and the floating builtins | as before (14c, 14e) |

None of the builtins of 14f is folded: in a context that needs a constant expression
(`static int z = __builtin_clz(16);`, an array size, `_Static_assert`) slopcc refuses
it as not a constant expression, where GCC folds it (D-144 choice 17).

`__builtin_memcpy` and the `__builtin_ctz` family are what `main`'s new allocator
(`sloplibc/src/malloc.c`, D-121) uses; their parsing and analysis were taken from the
14b and 14c branches unchanged, so the coming merge finds them in place.

### Atomic builtins

Added 2026-12-19 (D-200). Each works on a naturally aligned integer of 1, 2, 4 or 8 bytes
or on a pointer (§9 has the types and orders accepted). The address is in `%rcx`; `X` is
`b`, `w`, `l` or `q`, and `A` and `D` the registers of that width of `%rax` and `%rdx`:

| Builtin | Orders accepted | Code |
|---|---|---|
| `__atomic_load_n` | `RELAXED`, `ACQUIRE` | `movl (%rcx), %eax`, `movq (%rcx), %rax`, or `movsbl`, `movzbl`, `movswl`, `movzwl` `(%rcx), %eax` |
| `__atomic_store_n` | `RELAXED`, `RELEASE` | `movX A, (%rcx)` |
| `__atomic_exchange_n` | `RELAXED`, `ACQUIRE`, `RELEASE`, `ACQ_REL` | `xchgX A, (%rcx)` |
| `__atomic_add_fetch` | the same four | `lock xaddX A, (%rcx)`, then the operand added to the old value again |
| `__atomic_sub_fetch` | the same four | the operand negated first (`negl`, `negq`), then as `add_fetch` |
| `__atomic_compare_exchange_n` (strong) | success: the same four; failure: `RELAXED`, `ACQUIRE`, not stronger than success | the expected value loaded into `A`, the desired one into `D`, `lock cmpxchgX D, (%rcx)`; the old value in `A` is compared with the expected one (`cmpl`/`cmpq`, `sete`), which is the result, and stored to `*expected` when they differ |

An old value of 1 or 2 bytes is extended as its type says before it is used (`movsbl`,
`movzbl`, `movswl`, `movzwl`), and a sum is reduced to the type, so the result wraps as the
object does. `lock` and the instruction are one line.

**Why one sequence is enough for every order** (Intel SDM Vol. 3, "Memory Ordering" and
"Locked Atomic Operations"; x86-64 write-back memory):

- *Atomicity.* A load or store of 1, 2, 4 or 8 bytes at its natural alignment is one access.
  `xchg` with memory locks by itself, `xadd` and `cmpxchg` with the `lock` prefix.
- *Acquire load, release store.* A load is not reordered with a later load or store, and a
  store not with an earlier load or store. That is what `ACQUIRE` and `RELEASE` ask of a
  `mov`. The one reordering the processor does, a store delayed past a later load from
  another address, is allowed by both; only sequential consistency forbids it, which is why
  `=` on an `_Atomic` object is `xchg` (§10) and why a `SEQ_CST` store could not be a `mov`.
- *Read-modify-write.* No load or store crosses a locked instruction in either direction, so
  it is `ACQ_REL` whatever was asked, and `RELAXED`, `ACQUIRE` and `RELEASE` ask for less
  (D-144 choice 28). The same holds for both outcomes of `cmpxchg`, so the failure order
  needs no code of its own.
- *The compiler's side.* slopcc reorders nothing and removes nothing: each IR instruction
  becomes its code in order, and no value stays in a register from one to the next.

The IR keeps the order that was asked for: `load` and `store` marked `relaxed`, `acquire` or
`release` beside `seq_cst`, and `xchg.N`, `xadd.N` and `cmpxchg.N` with their orders. The
object may be `volatile` (2026-12-19; for a load also `const`): each of the five is then
marked `volatile` too, the read and the write of `*expected` are not, and the instructions
are the same, one access each, as GCC's are (`codegen/ir-atomicvol`).

**For the later sub-items.** 14k: an atomic access may get an address check before it, but
the access itself stays one instruction, made once. 14l: no access with an order may be
removed, duplicated, split, widened or merged, even when its result is unused; one marked
`volatile` also keeps its place among the other `volatile` accesses (5.1.2.3p6), `relaxed`
ones included. A later memory access may not move above an `acquire` (a load or
read-modify-write), an earlier one
not below a `release`, neither across `acq_rel` or `seq_cst`; `relaxed` ones may not swap
when they may name the same object. A `lock` line is one instruction with its operands. The
store to `*expected` happens only after a failed exchange.

### `__asm__`

The sources use four `__asm__` statements; each is in `run/asm` as it is written:

| Source | Statement |
|---|---|
| `sloplibc/src/xpair.h:138` (every maths file) | `__asm__("fsqrt" : "=t"(r) : "0"(x));` |
| `sloplibc/src/math.c:178` | `__asm__("sqrtsd %1, %0" : "=x"(r) : "x"(x));` |
| `tests/sloplibc/libc-test-mtrans.c:172` | `__asm__ volatile("fnstcw %0" : "=m"(cw));` |
| `tests/toolchain/probe.c:15` | `__asm__ volatile ("syscall" : "=a" (ret) : "a" (1L), "D" ((long)fd), "S" (buf), "d" (len) : "rcx", "r11", "memory");` |

The subset (`slopcc/lasm.c`, GCC's "Extended Asm" rules for x86-64): the constraints
`a c d S D` (one register), `r` (one of `%rax %rcx %rdx %rsi %rdi %r8 %r9`), `x`
(`%xmm0`-`%xmm7`, `float` or `double`), `t` (the top of the x87 stack, at most one
operand there), `m` (the lvalue in memory), a matching digit, and the modifiers `=`,
`+` and `&`; the clobbers `memory`, `cc`, the caller-saved general registers and
`%xmm0`-`%xmm15` (no operand is placed in a clobbered register); the template's `%N`,
`%[name]` and `%%`. Several letters in one constraint (`"rm"`, `"+rm"`) take the first
that applies in the fixed order `a c d S D`, `r`, `x`, `t`, `m` (D-144 choice 19). An
`r` operand gets one of the seven registers above that no other operand and no clobber
holds: an output never shares a register with an input (GCC may), and eight `r`
operands are refused (D-144 choice 20). A basic `__asm__` (no colon) goes through the
same template rules, so a `%` in it must be written `%%` and `"movq %rsp, %rax"` is
refused, where GCC takes basic asm text literally (D-144 choice 18; the sources' four
statements are all extended ones). **Decided by the owners (2026-12-13, D-144):** a
register operand written as a base or index register of a memory reference must be
64-bit. An operand substituted inside parentheses of the template (`1(%1)`,
`(%1,%2,4)`, `(,%1,1)`, `%[name]` there) whose register is 32, 16 or 8 bits wide is an
error at the operand: "__asm__ operand N, a register of W bits, is a base or index
register of a memory reference in the template (decided: only 64-bit address
registers, D-144); use a 64-bit operand (long, unsigned long or a pointer)". Only the
template's parentheses are counted (per line); a narrow operand outside them, an `m`
operand and literal text such as `(%%ecx)` are written as before (the last is the
assembler's to refuse). An operand in a general register is written with the name of its
size (`%al`, `%ax`, `%eax`, `%rax`, `%r8d`, ...). The back end loads the inputs into
their registers, writes the template, then stores the outputs, which are assigned to
their lvalues; nothing is kept in a register across the statement, so `memory` needs
nothing more. Each template line is written as a tab and the line's text without its
leading blanks (so `"movl %1, %0\n\taddl %2, %0"` gives two ordinary lines), an empty
line not at all, and there are no `#APP`/`#NO_APP` comments. Refused as not
supported yet (no source uses them, D-144 choice 8): other constraints and several
alternatives, operand modifiers (`%k0`), clobbers of callee-saved registers, clobbers
of the x87 stack (`"st"`, `"st(1)"`-`"st(7)"`: with `"st"` GCC takes a `t` input as
popped by the template, which slopcc does not model, so it would pop it a second time;
refused since the review round, D-144 choice 16), a bit-field or an `__int128` as an
operand, more operands than free registers, a memory
operand when `%rcx` and `%rdi` are both operands. An unknown clobber is an error, as
in GCC.

**Thread-local and atomic operands** (2026-12-19, D-200). A thread-local object is an
operand like any other: in a register through a load and a store, and as an `m` operand
written `%fs:x@tpoff+N`, as GCC writes it. Such a text is a memory operand only where the
segment counts: a template that takes its address (`leaq %0, %1`) would get the offset
without the thread pointer, with GCC as with slopcc (D-144 choice 27). An `_Atomic` object
as an operand is refused by the analysis (§9).

**`__asm__` outside a function** (2026-12-19, D-200). The template is copied as it is, at its
place in the source: no `%` substitution (a `%` is written once, unlike in a statement), no
tab added, no line dropped; only a missing final newline is added. An empty template writes
nothing. The text starts in `.text`, and slopcc names its own section again before whatever
follows, so a section the template leaves open does not catch later code (D-144 choice 23).
Refused: a template with a character outside ASCII, or with a NUL. Operands, qualifiers and
other string prefixes are refused earlier (§5, §9). The one use in the sources is
`tests/rust/optional-init.c`, whose lines `slopas` has to take as they are.

### IR additions

`i128`; `pair` (two `i64` to `i128`), `hi` (the high half; `trunc` gives the low one),
`umulw` (the 128-bit product of two `i64`), `clz`, `ctz`, `bswap`, `copyn` (copy a
size held in a vreg), `vastart`, `asm` (its operands and their vregs). For the thread
features: `xchg.N`, `xadd.N` and `cmpxchg.N` (`ORDER [FAILURE ORDER] [address], value` and
for `cmpxchg` `, desired`; the result is the old value), the orders of `load` and `store`,
`threadptr` and `trap`; a file-scope `__asm__` is a line `asm "..."` between the functions
and objects. A `param`, an
argument and a `ret` can be an aggregate (`[slotN] agg SIZE CLASSES`, `memory`,
`x87`), a call to a variadic or unprototyped function is marked `(%al set)`, and a
variadic function has the slot `(register save area)`. The hand-checked cases are
`tests/slopcc/codegen/ir-abi.c.in`, `ir-atomic.c.in` and `ir-atomicvol.c.in` with their
`.ir` files.

### What slopcc emits: the additions of 14f

These are added to §10 "What slopcc emits" and §13's additions; nothing else is new.

| Mnemonic | Operand forms |
|---|---|
| `leaq` | also `N(%rsp), %rdi` (`N` a non-negative multiple of 8, written also when 0) |
| `mulq` | `%rcx` |
| `bsrl`, `bsfl` | `%eax, %eax` |
| `bsrq`, `bsfq` | `%rax, %rax` |
| `bswapl` | `%eax` |
| `bswapq` | `%rax` |
| `lock xaddb`, `lock xaddw`, `lock xaddl`, `lock xaddq` | `%al`, `%ax`, `%eax`, `%rax`, then `(%rcx)` |
| `lock cmpxchgb`, `lock cmpxchgw`, `lock cmpxchgl`, `lock cmpxchgq` | `%dl`, `%dx`, `%edx`, `%rdx`, then `(%rcx)` |
| `xchgb`, `xchgw`, `xchgl`, `xchgq` | as in §10, now also with `(%rcx)` for the builtin |
| `ud2` | none |
| `movq` | also `%fs:0, %rax` alone, for `__builtin_thread_pointer` (§10 has it before `addq $x@tpoff, %rax`) |

`lock` is written on the line of its instruction, separated by one space; the operands
follow after a tab.

Small copies (D-144 choice 15) use only forms of §10: `movq M, %rax` and `movq %rax, M`,
`movl M, %eax` and `movl %eax, M`, `movzwl M, %eax` with `movw %ax, M`, `movzbl M, %eax`
with `movb %al, M`, with `M` one of `(%rcx)`, `D(%rcx)`, `(%rdi)`, `D(%rdi)`, after
`leaq M, %rdi` and `movq D(%rbp), %rcx`.

Already in the contract and now used in more places: `movsd`/`movss` with `%xmm0`-`%xmm7`
in both directions (register save area, structure eightbytes, `%xmm1` results),
`movq` to and from `%r8`/`%r9`/`%rdx`, `movl %eax, (%rdi)`/`4(%rdi)` and `movq %rax,
8(%rdi)`/`16(%rdi)` (`va_start`), `rep movsb`, `movl $N, %eax` for `%al`, and the x87
loads and stores of §13.

**`__asm__` lines** and the text of an `__asm__` outside a function (copied as written,
after a `.text` line when another section was open) are the only lines outside this
format. Of a statement: a tab, then one line of the
template without its leading blanks (spaces may separate the operands), with each
operand reference replaced by its register or memory
operand (a memory operand has one of the forms of §10). For Slopinux's sources these
are exactly `fsqrt`, `sqrtsd %xmmA, %xmmB` (two of `%xmm0`-`%xmm7`), `fnstcw D(%rbp)`
and `syscall`; `slopas` must accept these four, and other templates only to the extent
the assembler agent decides (record it with 14g).

### The border after 14f

Every 14f row of §10 "The border" is gone. Still refused, as not supported yet:

| WHAT | Refused where |
|---|---|
| `structures or unions aligned to more than 16 bytes passed or returned by value (no Slopinux source uses them)` | a parameter, argument or result |
| `__builtin_add_overflow, sub and mul with __int128 operands or results (no Slopinux source uses them)` | the call |
| the `__asm__` refusals of the section above (each with its own text) | the statement |
| `automatic objects aligned to more than 16 bytes` | as in 14d (D-140) |
| `an __asm__ template with characters outside ASCII`, `an __asm__ template with a NUL character` | an `__asm__` in or outside a function |
| `an __asm__ template with a \1 character` (the IR marks operands with it) | an `__asm__` statement |
| the uses of `_Atomic` and of the `__atomic_*` builtins that no source has (`++` and compound assignment, atomic pointers and floating types, atomic `__asm__` operands, the orders `SEQ_CST` and `CONSUME`, weak compare-exchange, ...) | by the analysis, §9 "Not done in 14c" (D-200) |
| a NaN with a payload | as in 14e |

### Tests

| Suite | What it checks |
|---|---|
| `slopcc-run-test` | gains `int128` (2,737 lines: every operator on ten values in every pair, the shifts at 0, 1, 63, 64, 65, 100 and 127, every conversion, rounding at the precision boundaries, static initializers, members, compound assignment and loops; since the review round also `switch` on `__int128` and `unsigned __int128` with labels of 2^64 and more, labels equal in the low half, unsigned labels in [2^63, 2^64), the extremes and enough labels for the binary search, and a zero divisor dying of SIGFPE in a child process for a dividend below 2^64, one of 2^64 or more and a signed remainder), `gnubuiltins` (1,064 lines: every builtin, the overflow builtins on 16 values in every pair and signedness against 19 result types; since the review round also every constant `__builtin_memcpy` size from 0 to 17 and every structure copy from 1 to 17 bytes at odd alignments of both ends, with the bytes around the destination checked, and structures assigned to themselves), `variadic` with `variadic.gcc.c.in` (254 lines: every argument class through `...`, the register save area and the overflow area in both directions, `va_copy`, `printf`, `snprintf`, `vsnprintf`), `structval` (semantics of structures by value, sizes 1 to 40; since the review round also a function returning in memory called through a pointer to a function returning the hidden pointer, which sees `%rax`) and `asm` (the four statements of the sources and the rest of the subset; since the review round also an `r` operand beside a clobbered register the template writes, an `m` operand through a pointer beside a `c` input, and an input-only `t` operand run 12 times with the x87 stack top compared before and after). Every line of `int128.out` and `gnubuiltins.out` was also computed independently in Python; `variadic.out`, `structval.out` and `asm.out` were checked by hand |
| `slopcc-abi-matrix` | `tests/slopcc/abi_matrix.py`: 1,595 generated signatures, each called in both directions (3,190 calls), over 182 types — every scalar type and 164 structures and unions chosen to reach each classification rule (INTEGER, SSE, both orders, X87, MEMORY by size, by a packed member and by X87UP without X87, INTEGER merged with X87 and X87UP giving INTEGER — `union { long double; unsigned char[16]; }` and `union { long double; long[2]; }`, added in the review round with two neighbours — `__int128` members, arrays, nested structures, bit-fields, unions merging classes, 16-aligned ones with a NO_CLASS eightbyte, packed structures inside structures, unions, arrays and each other, with 24 random nests two to four deep); every type alone, after five and six integer arguments, after seven and eight doubles, through `...` alone, after five longs and after seven doubles, and 160 random signatures of up to 16 arguments; every fourth call through a function pointer. Callees check every argument member and callers every result member (of a union, the member that covers every byte but a `long double`'s padding: `UNION_CHECK`; before the review round only the first member was set and checked); the pair of translation units is linked four times (A by slopcc and B by GCC, the reverse, both GCC, both slopcc) and every build must run every call without a mismatch |
| `slopcc-libc-math` | `tests/slopcc/libc_math.py`: 14e's second acceptance test. sloplibc's maths and number formatting (every `sloplibc/src/math*.c`, `intmath.c`, `printf.c`, `printf-float.c`: 13 sources) compiled by slopcc replace GCC's objects in a copy of `libsloplibc.a`; libc-test is linked against it twice (its own objects by GCC, and with its float, math, mtrans and printf parts compiled by slopcc too) and must pass like `libc-test.sh`'s default run |
| `slopcc-codegen-test` | gains `ir-abi`; the lifted refusals are replaced by the remaining ones (`struct-aligned-32-by-value`, `overflow-builtin-int128`, `asm-operands`, since the review round `asm-x87-clobbers`, and for the owners' decision of 2026-12-13 `asm-narrow-address-register`: 32-, 16- and 8-bit operands as base, as index, named, `+`, a fixed register and a matching input); the choice checks pin the accepted neighbours (64-bit and pointer operands in the same templates, narrow operands outside parentheses, an `m` operand, literal `(%%ecx)`); the choice checks pin the template lines and the small copies (8, 14, 15 and 17 bytes, a variable size, structures of 16 and 17 bytes) |
| `slopcc-codegen-fuzz` | gains an ABI section per program (below) |
| structure arguments (2026-12-19, the owners' decision in D-144 choice 7) | `slopcc-run-test` gains `argvalue` (153 cases: an argument that is an assignment, plain, in a comma, in `?:`, nested, through a pointer or variadic, with another argument that changes the object, before and after it; eight types: passed in memory for their size, a `long double` member and a `packed` member, on the x87, in one and two general registers and in a vector and a general one; the expected value is the standard's, and where C allows two values slopcc's left-to-right one). `slopcc-codegen-test` counts the copies of nine calls: one where a later argument may change the object, none otherwise. With the old late copy planted back, `argvalue` and 4 of these checks fail. No Slopinux source passes an assignment to such a parameter; 9 sources (10 runs) name an object before a call in the argument list and gain its copy, 402 lines of assembly in all. The generator of `slopcc-codegen-fuzz` is unchanged: it would have to avoid every call where GCC's late copy gives the other value |
| the thread features (2026-12-19, D-200) | `slopcc-run-test` gains `atomics` with `atomics.gcc.c.in` (every builtin on every integer type of 1 to 8 bytes and on object and function pointers, with every accepted order, against the same operation on plain integers: results, stored values, wrap-around, the bytes around the object, both outcomes of a compare-exchange; then four threads, two of them running GCC's code, on the same objects: counters of each width whose results must all differ, a spin lock, a compare-exchange loop, a reference count, a release and acquire handover), `trap` (SIGILL) and `threadabi` with `threadabi.gcc.c.in` (thread-local objects and structures with atomic members by value, variadic, as `__int128`, in builtins and `__asm__` operands, across both compilers and in a second thread; `__builtin_thread_pointer`; functions, data and a thread-local object defined by `__asm__` outside functions). `slopcc-codegen-test` gains `ir-atomic`, `ir-atomicvol`, the exact instruction of every builtin, width and order on a plain and a `volatile` object, the text and place of file-scope `__asm__`, and the refusals above. `slopcc-codegen-fuzz` gains an atomic section per program (below) |
| `slopcc-sema-test` | the `__builtin_memcpy` and ctz cases are the 14c branch's, which 14f's branch first took over by cherry-pick and now has through the merge of the 14e branch; the review round adds `switch-duplicates-int128` (duplicate labels found on all 128 bits, labels equal in the low half accepted; 14c's analysis already did this, no change to it) |

**The fuzzer's ABI section** (`tests/slopcc/codegen_fuzz.py`, class `AbiSection`, its
docstring): after each program, a program text of its own from its own random stream
(so every existing program is unchanged), with structures of integer, floating,
`__int128`, array and structure members, each with a hash function taking it by value;
functions of up to ten parameters of every type taking and returning structures and
scalars, each folding a hash of all its parameters into its result, called directly,
through pointers and with structure results as arguments; variadic functions reading up
to 14 arguments of every class with `__builtin_va_arg`; and `__int128` arithmetic.
`__int128` division and the conversions between `__int128` and floating types are not
generated: GCC compiles them into libgcc calls (`__udivmodti4`, `__floattidf`, ...),
which no Slopinux program may link; for the same reason the GCC build of `run/int128`
uses plain reference implementations of these operations (`#ifndef RUNTEST_SLOPCC`).

**The fuzzer's atomic section** (class `AtomicSection`, 2026-12-19): a second program text
per program from its own random stream, with static, thread-local and member objects of
every type the builtins take and sequences of the six builtins with random accepted
orders, operands and expected values, hashed and compared with GCC's. It runs one thread;
contention is the run test's. **A GCC fault it found** (seed 14, program 643; not slopcc's):
for `signed char a = 75;`, `__atomic_add_fetch(&a, a, __ATOMIC_ACQ_REL)` gives -31 with GCC
16.2.1 `-O2` instead of -106 (150 modulo 256), also under `qemu-x86_64`: GCC reads the
operand `a` a second time after the `lock xadd`, when it holds the new value. All four
widths are affected: with 75, 300, 75 and 75 in objects of 1, 2, 4 and 8 bytes `-O2` returns
-31, 900, 225 and 225 where -106, 600, 150 and 150 are right, as GCC `-O0` and slopcc give;
the objects themselves end up right. `__atomic_sub_fetch(&a, a, ...)` did not show it, nor
did a `volatile` read of the operand. The fuzzer therefore reads the operand object of an
`add_fetch` or `sub_fetch` as `volatile`. No source has such a call.

**What the tests cannot show.** With `lock` removed from `xadd` the contended counters of
`atomics` fail only by chance: the review saw `slopcc-run-test` pass, then 3 of 8 runs in the
container and 4 of 6 under `qemu-x86_64` differ. With `lock` removed from `cmpxchg` the
program passed in the container, where the x86-64 code is emulated. The sure guard for both
is the instruction check of `slopcc-codegen-test`. With `xchg` replaced by three `mov`s the
program's lock fails. The order of
plain loads and stores is the processor's, so no test of ours tells an acquire load from a
relaxed one: both are the same `mov`.

### Real sources

On 2026-12-20, with `main`, `slopas`, `slopld` and `sloparc` merged: **392 runs, 392
compiled and assembled (2,338,387 lines of assembly), 0 refused, 0 failed**. The numbers below are from 2026-12-13.

`slopcc-codegen-sources` before 14f (on the 14e base at `c3b0099d`, which carries
`main`'s new allocator): 316 runs, 92 compiled and assembled, 224 refused, 0 failed; the
refusals were calls to variadic functions (192 runs, 923 items), structures returned by
value (24, 228), variadic definitions (21, 37), structures passed by value (14, 65),
`__asm__` (12, 14), `__builtin_clzl` (5, 5), `__builtin_ctzl` (4, 4),
`__builtin_memcpy` (4, 10), `__int128` arithmetic (3, 6), `__builtin_bswap16` (1, 2),
`__builtin_bswap32` (1, 2), `__int128` objects (1, 2), and one run with one item each
for `__builtin_mul_overflow`, `__builtin_unreachable`, `__builtin_va_arg` and
`__builtin_va_copy`. After 14f: 320 runs (slopcc's four new sources added), 320
compiled and assembled (2,044,933 lines of assembly; 2,047,031 after the review round's
small copies, +2,098 lines or 0.10%), 0 refused, 0 failed. No refusal
remains in the sources; the remaining refusals of the compiler are listed in "The border
after 14f".

### Mutation check

Each mutant was applied alone to the 14f code, slopcc rebuilt, and the focused suites
run in order until one failed: the five new run tests, `slopcc-abi-matrix`,
`slopcc-codegen-fuzz` with 300 programs, `slopcc-codegen-test`. The script lives
outside the tree; three first versions did not compile (an unused variable under
`-Werror`) and were replaced by the versions below.

| Mutant | Killed by |
|---|---|
| abi: INTEGER merged with SSE gives SSE | ABI matrix |
| abi: MEMORY only above 32 bytes | run tests |
| abi: a member at an unaligned offset (packed) not MEMORY | ABI matrix |
| abi: X87UP without X87 not MEMORY | ABI matrix |
| abi: a `long double` structure not returned in `%st0` | ABI matrix |
| x86: a 16-aligned aggregate on the stack aligned to 8 | run tests |
| x86: a two-register argument started in registers when one is left | ABI matrix |
| x86: `%al` always 0 for variadic calls | run tests |
| x86: `va_start`'s `fp_offset` with a stride of 8 | run tests |
| x86: `overflow_arg_area` ignoring named stack arguments | ABI matrix |
| x86: `clz` off by one | run tests |
| x86: the second integer result eightbyte in `%rcx` | ABI matrix |
| x86: `ctz` computed with `bsr` | run tests |
| l128: addition without the carry | run tests |
| l128: subtraction with the borrow reversed | run tests |
| l128: multiplication subtracting a cross product | run tests |
| l128: a shift by 64 taken as a small shift | run tests |
| l128: an arithmetic shift by 64 or more losing the sign | run tests |
| l128: the shift count masked to 63 | run tests |
| l128: long division comparing high halves with `>=` | run tests |
| l128: long division one step short | run tests |
| l128: the signed quotient's sign from the AND of the signs | run tests |
| va_arg: the general register limit ignoring the class's registers | run tests |
| va_arg: the vector register limit ignoring the class's registers | run tests |
| va_copy copying 8 bytes | run tests |
| overflow builtins: the result inverted | run tests |
| bswap16 shifting by 8 | run tests |
| asm: a matching input placed in another register | run tests (after a new case: it first **survived**, because the value was still in `%rax`; `run/asm` now has two matching pairs in one statement) |
| asm: two `r` operands sharing a register | run tests |
| return: a MEMORY result not copied through the hidden pointer | run tests |

**The review round's mutants** (the independent review's survivors and three new ones
for the small copies), each applied alone with slopcc rebuilt, from
`build/scratch/mut3.py` and `eqmut.sh` (outside the tree):

| Mutant | Fate |
|---|---|
| A1: abi, X87/X87UP with INTEGER gives MEMORY (the merge rules swapped) | killed by the ABI matrix (test 780, `ULc16`); it survived before the new unions |
| S1: lasm, clobbered registers no longer kept out of the `r` picks | killed by `run/asm` (`r operand beside a written clobber`) |
| S3: lasm, a memory operand's base always `%rcx` | killed by `run/asm` (`m through a pointer beside a c input`: SIGSEGV) |
| S2b: x86, an input-only x87 operand never popped | killed by `run/asm` (12 statements: under Rosetta the value and the stack top differ; under `qemu-x86_64`, which does not model x87 stack faults, the stack-top check) |
| L1: l128, a zero divisor with a dividend of 2^64 or more runs the long division | killed by `run/int128` (`zero divisor, dividend of 2^64 or more: SIGFPE`) |
| R1: lstmt, a MEMORY return does not name the hidden pointer as the `ret` value | **equivalent** in the code slopcc emits: it only removes a reload of `%rax` before `leave`; at all 127 removed reloads (the ABI matrix and four run tests) `%rax` already holds that slot's value, stored there just before the copy, which does not touch `%rax`. Caught by the IR file `ir-abi.ir`; `run/structval` now also reads `%rax` after such a call, so a later copy that uses `%rax` (a small copy does, but MEMORY results are over 16 bytes) would be seen |
| C1: cgen, a register aggregate's parameter slot not padded to eightbytes | **equivalent**: every slot before it is aligned to 8 or 16, so rounding the next offset gives the padding anyway; the assembly of the ABI matrix and five run tests is identical with the mutant |
| K1: small copy, a 2-byte piece loaded with `movzbl` | killed by `run/gnubuiltins` and `run/structval` |
| K2: small copy, 2 remaining bytes copied as two 1-byte pieces | equivalent in behaviour; killed by `slopcc-codegen-test` (the 14-byte check, added for it) |
| K3: small copy also for volatile structures | killed by `slopcc-codegen-test` (D-140 choice 17's checks) |

## 15. sloplibc and libc-test built by slopcc's tools alone (14i)

`make slopcc-libc` builds sloplibc's `start.o`, `libsloplibc.a` and
`libsloplibc-debug.a` (the debug allocator) and libc-test against each with `slopcc`,
`slopas`, `sloparc` and `slopld` only, in its own tree `build/slop/`, beside the GCC
build, which is unchanged (D-145 choice 1). Design decision: D-145
(docs/slopcc/DECISIONS.md), which also lists the agent's choices awaiting the owners
and two open design questions.

### The build

| Step | Command (`scripts/slopcc-libc.mk`; each tool by its bare name) |
|---|---|
| a C file of sloplibc | `slopcc -S OPTS -o X.s X.c`, then `slopas -o X.o X.s` |
| `start.S`, `syscall.S`, `sigreturn.S`, `thread-start.S` | `slopcc -E -P OPTS -o X.s X.S`, then `slopas -o X.o X.s` |
| `malloc-debug.o` | as a C file, from `malloc.c` with `-DSLOP_MALLOC_DEBUG=1` |
| a libc-test part | as a C file with `-Isloplibc/src` (and `-DSLOP_MALLOC_DEBUG=1` for the debug build) |
| `libsloplibc.a`, `libsloplibc-debug.a` | `sloparc rcs LIB OBJECTS`, the GCC build's members in its order |
| `libc-test`, `libc-test-debug` | `slopld -static -Map=P.map -o P OBJECTS start.o LIB`; the ELF audit with the map follows outside the restricted build |

`OPTS` are the GCC build's `-I`, `-D` and `-U` options (`-Isloplibc/include
-Isloplibc/arch/x86_64 -Islopinit -Isloplogd -U_FORTIFY_SOURCE`); slopcc refuses GCC's
other options, whose effects are its fixed behaviour or features it does not have
(D-145 choice 3). Each C file is two commands; the build does not use `slopcc -c`
(below; choice 2). An object depends on every header and on the tools (no `-MMD`).

### Built with slopcc alone (criterion 12.4)

The owners' rule (D-095 item 24, batch 8 answer 292.a): the build runs in the normal
build container with a tool list restricted to the slop tools and the non-compiler
build tools, plus a check of the recorded compile and link commands. The check was
rewritten after the review of PR #212, which beat the first version (a word-by-word
search of the record) in 15 ways (D-145 choice 4).

`scripts/slopcc-build.py build build/slop scripts/slopcc-libc.mk all ...`, run by `make
slopcc-libc`:

1. hashes every file below the source directories (`--source-dirs`; for this build
   `SLOPB_SOURCE_DIRS` = `sloplibc slopinit sloplog tests/sloplibc scripts`, 296 files,
   among them the makefile, which must be there) and the four tools. Not the rest of the
   tree: a write elsewhere during the build (into another agent's worktree below an
   ignored directory, say) is no change of what the build reads, and step 7 shows the
   build read nothing else (D-145 choice 4, since the maintainer's review of
   `c71a9d34`);
2. removes `build/slop/`, `build/slop.replay/` and `build/slop.src/` and makes `build/slop/toolbin/`, symbolic links to `mkdir` and
   `slopcc`, `slopas`, `sloparc`, `slopld`: the build's whole `PATH`;
3. runs `make -r -f scripts/slopcc-libc.mk all` (a makefile of its own, so no parse-time
   `$(shell ...)` of the main Makefile runs) with `env -i PATH=build/slop/toolbin`
   (and `HOME`, `LC_ALL=C`) in a process group of its own, with
   `SHELL=scripts/slopcc-record.sh`, which appends every command make hands to a shell
   to `build/slop/commands.rec` before it runs (its name must not begin with a shell's
   name, or GNU make would run simple commands without it); whatever is left of the
   process group when make ends is killed;
4. hashes the source directories and the tools again: the build changed neither;
5. checks `toolbin` is unchanged and that `command -v` finds there none of the forbidden
   names (D-145 choice 5) nor any program on this host's `PATH` with such a name, and
   does find `slopcc`;
6. holds every recorded command to one of six fixed forms, read as shell words: only the
   characters `A-Z a-z 0-9 _ . / = + , : @ % -` (no quoting, expansion, glob,
   redirection, pipe or second command), a program by its bare name, outputs below
   `build/slop/`, sources and `-I` directories as relative paths into the source tree:

   | Form | Arguments |
   |---|---|
   | `mkdir -p DIR...` | directories below `build/slop/` |
   | `slopcc -S [UBSAN_FLAGS] OPTION... -o FILE.s SOURCE.c` | `OPTION` is `-IDIR`, `-DNAME[=VALUE]` or `-UNAME`; `SOURCE` one of the build's sources; since 14k the two words `-fsanitize=undefined,float-cast-overflow -fsanitize-trap=all`, both, in that order, directly after `-S`, for the UBSan builds (D-150 choice 12); since 14l one `-O0` or `-O1` directly after `-S` and those two words, `slopcc -S [UBSAN_FLAGS] [-O0\|-O1] OPTION...` (D-151 choice 10: the stage-2 build and `SLOPB_OPT=-O1`; another level, a second `-O`, an `-O` elsewhere and an `-O` in the `-E -P` form fail the check) |
   | `slopcc -E -P OPTION... -o FILE.s SOURCE.S` | the same for a `.S` file |
   | `slopas -o FILE.o FILE.s` | the `.s` written by an earlier `slopcc` command |
   | `sloparc rcs FILE.a FILE.o...` | objects written by earlier `slopas` commands |
   | `slopld -static -Map=FILE.map [--wrap=NAME]... -o FILE INPUT...` | objects of `slopas`, archives of `sloparc`; `NAME` a C identifier, `--wrap` in no other spelling or position |

   Each output is written by one command; every source is compiled, and `start.o`, the
   two libraries and the two programs are written;
7. **replays** the build: runs the recorded `slopcc`, `slopas`, `sloparc` and `slopld`
   commands itself (not through make or a shell; compiles and assemblies in parallel),
   with the tools hashed in step 1, into `build/slop.replay/`, from `build/slop.src/`: a
   copy of the files below the source directories and nothing else (a symbolic link
   below them fails the check). A file the build read anywhere else, by a relative
   path, an `-I` path or an `#include`, is missing there, and the replayed command
   fails ("... failed in the replay, which reads only a copy of the source directories
   (a file read outside the source directories?)"), so every file the build reads is
   one steps 1 and 4 hash;
8. requires every file below `build/slop/` but `commands.rec` and `toolbin/` to be a
   regular file the replay wrote, byte for byte (a link map after the directory name),
   and the replay to have written nothing `build/slop/` lacks;
9. writes `build/slop/.built`, the SHA-256 of each of those files, and removes the
   replay and the copy.

Every target that uses the build (`slopcc-libc`, `slopcc-libc-test`,
`slopcc-libc-compare`, the two initramfs images, the ELF audits
`build/.audit-slopb-*`) first runs `scripts/slopcc-build.py verify build/slop`:
the files must still be those of `.built`.

**What the check guarantees** (D-145 choice 8): when it passes, every file below
`build/slop/` is exactly what slopcc, slopas, sloparc and slopld (as hashed before the
build) make from the source directories (as they were before and after the build) with the
recorded commands, and every recorded command is one of the six forms. Steps 7 and 8
carry this: an object or assembly swapped in, a record entry deleted or added, a file
written by make itself (`$(file ...)`) or by a program the record does not show, a
command hidden in any way, all leave `build/slop/` different from the replay.
**What it does not see:** the record holds only the commands make hands to a shell,
not programs those commands start nor make's built-ins; a foreign tool run during the
build whose output does not reach `build/slop/` (it is not detected, and it changes
nothing that is used); a file outside the tree named by an absolute path in a source
(`#include "/..."`, which the replay reads as the build did; the forms keep absolute
paths out of the commands); a source changed and restored between the two hashes in a way
that leaves no trace in the outputs; processes that leave make's process group and
change files after the check (`verify` catches a change before use unless `.built` is
rewritten to match); and anything done with the rights to change the host's own
programs or the check itself (root, as in CI's `make check (root)` job). A build that
runs inside the checking process's own account cannot be proven honest beyond that.

On 2026-12-13 in the dev container, after the merge of the final 14f head: 320
recorded commands (108 `mkdir`, 102 `slopcc -S`, 2 `slopcc -E -P`, 104 `slopas`, 2
`sloparc`, 2 `slopld`); 214 files below `build/slop/` reproduced by the replay; 43
forbidden names probed (the list's 27 and this host's programs of those names; the
number depends on the host); 24 s for the build, the replay and the audits. Since the
review of `c71a9d34`: 296 files hashed below the source directories and copied for the
replay, the other counts unchanged. On 2026-12-19, with the thread library in sloplibc:
371 recorded commands (125 `mkdir`, 117 `slopcc -S`, 4 `slopcc -E -P`, 121 `slopas`, 2
`sloparc`, 2 `slopld`), 332 files hashed and copied, 248 files reproduced; the forms and
the makefile did not change. Later that day, with `main` at `76f6967a`: 377 recorded
commands (127 `mkdir`, 119 `slopcc -S`, 4 `slopcc -E -P`, 123 `slopas`, 2 `sloparc`, 2
`slopld`), 334 files hashed and copied, 252 files reproduced. `main` added one source to
libc-test (`libc-test-fork.c`) and links it with `--wrap=free`, so both `slopld` commands of
`scripts/slopcc-libc.mk` now have `--wrap=free`, a form the check already knew.

### `slopcc -c`

```
slopcc -c [-I dir] [-D name[=value]] [-U name] [-o out.o] file.c
```

The owners' decision (2026-12-19, D-145 choice 2): `slopcc -c` starts the `slopas` that
lies in the same directory as `slopcc`. The object is byte for byte the one `slopcc -S`
and that `slopas` give by hand (`slopcc-codegen-sources` checks it for every real C
source). In order (`slopcc/main.c`, `slopcc/driver.c`):

1. the source is compiled as with `-S`, into an anonymous file in memory
   (`memfd_create`); an error of the source ends here, and slopas does not run;
2. slopcc's own directory is the one of `/proc/self/exe`, the file the kernel started:
   no search of `PATH`, no option, and a symbolic link to slopcc does not count;
3. `DIRECTORY/slopas -o /proc/self/fd/N /proc/self/fd/M` runs with an empty environment,
   and slopcc waits for it;
4. only if slopas ended with status 0 and wrote something does slopcc open the output
   (`-o`, else the input's base name with `.o` in the current directory) and copy the
   object into it, under the rules of `-S` (§10): a new file has mode 0644 less the umask
   and is removed if it cannot be written whole.

Status 1 with a message when slopas is missing, cannot run, fails, is killed or writes
nothing; the output is then not touched. A refusal of slopas (only an `__asm__` template
can cause one) names `/proc/self/fd/M:LINE`, a line of the `-S` text. `.S` and `.s` files
are usage errors (status 2): `slopcc -E` and slopas take those. `/proc` must be mounted.

### What runs where

| Build | slop-built | Where it runs |
|---|---|---|
| `build/slop/`: `start.o`, `libsloplibc.a`, `libsloplibc-debug.a`, `libc-test`, `libc-test-debug` | yes: slopcc, slopas, sloparc, slopld | `slopcc-libc-test` (host, `scripts/tests/libc-test.sh` with `LIBC_TEST_SUITES`), `run-test-libc-slopcc` and `run-test-libc-slopcc-debug` (QEMU) |
| `build/obj`, `build/lib`, `build/bin`: sloplibc, libc-test and every other binary | no: GCC, GNU as, GNU ar, GNU ld, as before | unchanged |
| the UBSan builds (`libsloplibc-ubsan*.a`, `libc-test-ubsan*`, every `*-ubsan`) | no: GCC with `UBSAN_FLAGS` (slopcc's own instrumentation is 14k) | unchanged |
| slopcc, slopas, slopld, sloparc themselves | no: GCC (self-hosting is 14m) | unchanged |
| `slopcc-libc-math` (14e's test: slopcc's maths objects in a copy of the GCC library, GNU as and GNU ld) | partly | unchanged |

### Tests

| Target | What |
|---|---|
| `slopcc-libc` | the restricted build, its check and replay (above), then the ELF audit of both programs |
| `slopcc-build-check-test` | `tests/slopcc-build/slopcc_build_check_test.py`: 52 small builds (`tests/slopcc-build/buildcheck/cases.mk`) made and checked by `scripts/slopcc-build.py`, each in a source tree of its own below `build/` (copies of the driver, the recorder, the makefiles and the sources, which are kept as `NAME.c.in` and `s.S.in`, never `NAME.c`, because `make analyze` and `slopcc-diff` take every `*.c` in the tree as a project source; the source directories are the fixtures' directory and `scripts`): 4 must pass (one with objects under `obj/as/ld/` and `-DMODE=as -DLD=ld`, one that writes below `.claude/worktrees/`, outside the source directories, during the build), 48 must fail, each with the message of the check meant for it: the review's attempts EV01–EV19 (for each, the test checks the attempt really ran), EV14 and EV17 with their record entries deleted, an object from outside linked in, an object no recorded command wrote, `gcc` added to `toolbin`, a `toolbin` link changed, an uncompiled source, a program changed after the check (caught by `verify`), slopcc overwritten during the build, a command added to the record, `-I/usr/include`, an output written twice, a command substitution inside a `-D` option, slopas on assembly no recorded slopcc wrote; and the `--wrap` cases: a program whose link needs `--wrap=bc_get` must pass and, run, exit with 42 (41 without the wrap), and slopld commands with `--wrap=` empty, a name that is not a C identifier, two names joined by a comma, `--wrap NAME` as two words, `-wrap=`, `-Wl,--wrap=`, `--wrap=` before `-Map=`, after `-o FILE`, after the inputs, followed by `-static` or by a bare word must fail (in five of them slopld itself accepts the spelling, and the test checks the program was linked); and a source changed during the build, a compile that reads a macro-only header outside the source directories (`tests/slopcc-build/bcout/out.h`), and that header changed by the build before the compile. Its recipe also runs `tests/slopcc-build/slopcc_libc_target_test.py` (issue #389): the real `slopcc-libc` target on a stand-in verified build with current stamps must fail with `libsloplibc.a` removed and with `bin/libc-test` changed, and pass after restoring them, leaving a verified build |
| `slopcc-libc-test` | `scripts/tests/libc-test.sh` on `build/slop/bin/libc-test` and `libc-test-debug`, every run the GCC builds get (no arguments, one and three arguments, the memory-limited run, standard error order, the direct standard-input read, termination); must pass completely |
| `slopcc-libc-compare` | `tests/slopcc-build/libc_compare.py`: each of the 123 objects (104 until 2026-12-19) assembled again by GNU `as` from slopcc's assembly (equal to slopas's under `as_elf.py`'s comparison: sections, contents, symbols, relocations, not byte identity) and compared with the GCC-built object of the same source and options; the archives and programs compared with GCC's (D-145 choice 7) |
| `slopcc-libc-compare-test` | `tests/slopcc-build/libc_compare_test.py`: 23 pairs of small builds (`tests/slopcc-build/libccompare/NAME.c.in`, copied to `NAME.c` below `build/`), one good, each other with one difference the comparison must report with its message: an undefined symbol, slopas's object unlike GNU `as`'s (and not counted as equal), archive members, a global object's size, a binding, a block-scope static's size, a local function GCC keeps, an initial value, a relocation target, an unlisted constant static, the linked members and globals, a missing GCC archive (a FAIL line, not a traceback), a file-scope static's initialiser lost (`static int bc_s = 7;` against `static int bc_s;`) and one gained, a global's initialiser lost, a thread-local object's initial value, size and (block-scope) size, and the list `GCC_CALLS` (the listed call in another object, no longer there, another name missing, a source that names the function itself); the good pair holds `static int bc_zero = 0;`, which must compare equal |
| `run-test-libc-slopcc`, `run-test-libc-slopcc-debug` | QEMU boots of `build/slopcc-libc-test-initramfs.cpio` and `-debug-`: the slopcc-built libc-test as `/init`, `libc-test: PASS` on the console |
| `slopcc-libc-repro` | `scripts/tests/slopcc-repro-test.sh`: `start.o`, both libraries, both programs and both images byte-identical in two clean build directories; last in `make check`, apart from `repro-check` (D-145 choice 13) |

### Results with the thread library (2026-12-19)

After `main`'s thread library came in through the lower layers (D-200, D-214), the
restricted build needed no change: slopcc, slopas, sloparc and slopld build sloplibc and
libc-test with thread-local objects, atomic builtins, `__asm__` outside functions and the
four `.S` files, and no GCC takes part. Dev container, Rosetta unless said otherwise:

| Target | Result |
|---|---|
| `slopcc-libc` | PASS: 371 commands, 332 files hashed, 248 files replayed |
| `slopcc-libc-compare` | PASS: 121 objects equal to GNU `as`'s from the same assembly; against GCC's the same 544 defined and 1,916 undefined global symbols, 46 global objects of the same sizes, 200 named objects of the same contents, 134 block-scope statics; 142 archive members, 944 index entries, 140 linked members, 1,008 global symbols of the programs |
| `slopcc-libc-compare-test` | PASS: 23 cases |
| `slopcc-build-check-test` | PASS: 52 cases |
| `slopcc-diff` | PASS: 390 runs of 350 sources, 4 `.S` objects |
| `slopas-diff` | PASS: 713 of 713 objects the same (674 from `gcc -S`, 4 `.S` files, 35 code generator programs) |
| `slopld-diff` | PASS: 78 links, 77 with a `PT_TLS`, 26 runs identical |
| `sloparc-test` | PASS: 133 checks; the build's 6 archives, 328 members |
| `slopcc-codegen-test` | PASS: 587 checks, `slopcc -c` among them |
| `slopcc-codegen-sources` | PASS: 390 runs, all compiled; `slopcc -c` gives slopas's object for each |
| libc-test under `qemu-x86_64`, default and debug | the slopcc and GCC builds give byte-identical standard output and error; the checks that fail (environment entries, `access` as that user, `RLIMIT` and `close_range` cases, a thread's stack allocation) fail in both |

Expected differences, each counted: 2 `FOLDED` constant statics, 1 `GCC_CALLS` entry
(`memset` in `netdb.o`, D-145 choice 7), 2 GCC switch tables, 25 GCC clones, 841 local
functions GCC inlined, 233 unused header static functions. Relocations in the objects:
`R_X86_64_64` 49,866, `PLT32` 11,134, `PC32` 8,521, `TPOFF32` 152, no `GOTTPOFF`.

### Results with `main` merged again (2026-12-19)

With `main` at `76f6967a`, 14f at `e92b60c6`, 14g at `81878b52` (which refuses assignments
to `.`) and 14h at `ecdf1d24` merged; dev container, Rosetta unless said
otherwise:

| Target | Result |
|---|---|
| `slopcc-libc` | PASS: 377 commands, 334 files hashed, 252 files replayed |
| `slopcc-libc-compare` | PASS, no new allowance: 123 objects equal to GNU `as`'s; 549 defined and 2,020 undefined global symbols, 46 global objects, 206 named objects, 142 block-scope statics; 142 archive members, 946 index entries, 140 linked members, 1,014 global symbols of the programs; 853 functions GCC inlined, the other expected differences as above |
| `slopcc-libc-compare-test`, `slopcc-build-check-test` | PASS: 23 and 52 cases |
| `slopcc-test`, `slopcc-sema-test`, `slopcc-codegen-test` | PASS: 422, 852 and 683 checks |
| `slopas-test`, `slopld-test` | PASS: 6,612 and 848 checks (3 of `slopld-test` skipped under Rosetta) |
| `slopcc-diff` | PASS: 393 runs of 352 sources, 3,894,164 tokens, 4 `.S` objects |
| `slopas-diff` | PASS: 718 of 718 objects the same (679 from `gcc -S`, 4 `.S` files, 35 code generator programs); nothing assembled assigns to `.` |
| `slopld-diff` | PASS: 79 links, 78 with a `PT_TLS`, 26 runs identical |
| `slopcc-codegen-sources` | PASS: 393 runs, all compiled; `slopcc -c` gives slopas's object for each |
| `slopcc-sema` | PASS: 393 runs, 9,432 items of the sources and 479 of the cases equal to GCC's |
| libc-test under `qemu-x86_64`, default and debug (run before the second merge of the day, which left every file of `build/slop/` byte-identical) | the slopcc and GCC builds fail the same checks (as above); one more, "joining workers releases their TLS and stack mappings", fails now and then in both (default build, four runs each: 1 slopcc, 2 GCC) |

At first the last two suites failed on `main`'s new `tests/rust/optional-init.c`, which uses
`__atomic_load_n` and `__atomic_store_n` on a `volatile int`; since 14c's `1fd09fcb` the
`__atomic_*` builtins accept `volatile` objects (D-200).

### Results with `main` at `69735db1` (2026-12-20)

With 14a to 14e in `main`, 14f at `02f61e34` (the classes of nested packed members, §14),
14g at `6673fdd4` and 14h at `14954e08` merged. Every one of the 254 files below
`build/slop/` is byte-identical to the build before the merges. Dev container:

| Target | Result |
|---|---|
| `slopcc-libc` | PASS: 377 commands, 335 files hashed, 252 files replayed |
| `slopcc-libc-compare` | PASS: every count as above, no new difference |
| `slopcc-libc-compare-test`, `slopcc-build-check-test` | PASS: 23 and 52 cases |
| `slopcc-test`, `slopcc-parse-test`, `slopcc-sema-test`, `slopcc-codegen-test` | PASS: 422, 450, 852 and 683 checks |
| `slopcc-abi-matrix` | PASS: 1,595 signatures, 3,190 calls in each of 4 builds |
| `slopas-test`, `slopld-test` | PASS: 6,612 and 848 checks (3 of `slopld-test` skipped under Rosetta) |
| `slopcc-diff` | PASS: 393 runs of 352 sources, 3,894,660 tokens, 4 `.S` objects |
| `slopcc-sema` | PASS: 393 runs, 9,435 items of the sources and 479 of the cases equal to GCC's |
| `slopcc-codegen-sources` | PASS: 393 runs, all compiled, 2,339,685 lines of assembly; `slopcc -c` gives slopas's object for each |
| `slopas-diff` | PASS: 718 of 718 objects the same, 890,796 instructions |
| `slopld-diff` | PASS: 79 links, 78 with a `PT_TLS`, 26 runs identical; slopld 353,611 relocations exact, 20,248,010 bytes |

**Run times and limits of `slopcc-libc-test`.** CI on
`e5a650c1` failed it with `slopcc-debug limited exited 124`: the run under
`ulimit -v 32768` was killed at the 60 s that `limit_for_tag` in
`scripts/tests/libc-test.sh` gives every tag without an entry of its own, and neither tag
of the slopcc build, `slopcc` and `slopcc-debug`, had one. Measured with the
script's own commands in the test VM of D-070 (`qemu-system-x86_64` with TCG, 2 CPUs, 1 GB,
other containers running); every run passed:

| Run | GCC | slopcc |
|---|---|---|
| default, no arguments | 2.8 s | 10.3 s |
| default, limited | 8.0 s | 29.3 s |
| debug, no arguments | 13.8 s | 172.4 s |
| debug, limited | 51.2, 46.0, 38.9 s | 666.7, 625.0 s |

The rule of D-081 and D-191 (4 × the slowest run, rounded up to 30 s, at least 60 s) gives
`slopcc` 120 s (117.2) and `slopcc-debug` 2,670 s (2,666.8); both are in `limit_for_tag`
since 2026-12-20 (D-145), and `make libc-test-limits` pins them. GCC's limits are
unchanged (`debug` 360 s: D-191 measured 86 s at the slowest).

What this costs on CI: no run there has finished with the new limits yet. With the
memory-limited `slopcc-debug` run killed at 60 s, `slopcc-libc-test` took 163 to 220 s in
five of the six `make check` jobs of `e5a650c1`, `873de1d0` and `281ae914`, and 272 s in the sixth, where all four
long `slopcc-debug` runs were killed; GCC's four builds took 99 to 193 s in the same jobs. In
the VM the memory-limited run takes 3.9 times the plain one, so the whole suite should
take 4 to 8 minutes on CI (an estimate), beside other suites of a `make check` job of 35
to 37 minutes. A hung `slopcc-debug` run is reported only after 44.5 minutes.

### Results with `main` at `08d0a4d1` (2026-12-20)

With 14f at `3610d2fa` and 14h at `e3e5328f` merged, which both carry 14g from `main`.
Nothing outside `docs/` changed, the 254 files of a new `build/slop/` are byte-identical,
and every suite of the table above gives the same result and counts, as does
`sloparc-test` (133 checks). slopas and slopld refuse nothing of the merged output: 718 of
718 inputs of `slopas-diff`, every `slopcc -c` of the 393 runs and all 79 links. CI on
`873de1d0` (run 50561838554, the same code) passed `make run-tests` and every suite of `make
check` but `slopcc-libc-test`, whose only failure was the 60 s limit of `slopcc-debug
limited` (above).

### Results (2026-12-13)

**State: done and merged; the plan row's acceptance was met by CI on `c71a9d34`**
(run 49093300899, 2026-12-13): all three jobs passed (`make run-tests` with the QEMU
boots of both slopcc builds, `make check`, `make check (root)`); in the `make check`
jobs `slopas-diff: PASS`, `libc-test: PASS (slopcc, slopcc-debug)`,
`slopcc-libc-compare: PASS` (104 objects equal to GNU as's), `slopcc-libc-compare-test:
PASS (13 cases)`, `slopcc-libc-repro: PASS` (two clean builds of the slopcc build are
byte-identical). The root job's first attempt failed on the flaky 404 test that PR #222
fixes, outside 14i; its rerun passed; the job took 43 minutes. The row asks for
libc-test passing, default and debug-allocator builds, built by slopcc's tools, on the
host and in QEMU: nothing of it is missing. The maintainer's review of `c71a9d34`
changed the check and the comparison only (the source directories, `.bss` statics;
below); the next CI run must pass them again. The component slopcc stays UNIT-TESTED:
14j to 14n are open.

Before (kept for the record): CI on `745bfbd4` (run 49055413309) booted both slopcc-built
libc-tests in QEMU (`run-test-libc-slopcc` PASS in 2 s, `run-test-libc-slopcc-debug`
PASS in 34 s of its 60 s limit) and ran `slopcc-libc` (PASS); its two `make check`
jobs stopped at `slopas-diff` before `slopcc-libc-test`, `slopcc-libc-compare` and the
negative tests, which have therefore never run on x86-64 hardware. The owners decided
D-145's questions A and B on 2026-12-13; with 14f and 14g's implementations merged,
`slopas-diff` passes (626 of 626 inputs) and the next CI run reaches them; it did, on
`c71a9d34` (above).

Local results after the maintainer's review of `c71a9d34` (2026-12-13, dev container,
one at a time): `slopcc-libc-compare-test` PASS (16 cases; against the old comparison
`bss` and `initialised` passed wrongly, `global-bss` already failed, through the kind
of section of the defined symbol), `slopcc-libc-compare` PASS with no new allowance,
every count as before but **160 named objects with the same initial contents (99
before: the 61 file-scope statics in `.bss` now compared too)**; `slopcc-build-check-test`
PASS (52 cases; against the old driver `ignored-write` failed wrongly, `read-outside`
passed and `read-outside-changed` failed only as a changed file), `slopcc-libc` PASS
(320 commands, 296 files hashed below the source directories and copied, 214 files
replayed), `decisions-check` PASS. The analyzer's compile line PASS on `m1.c.in` (plain
and with `-DMUT_BSS`, `-DMUT_INIT`, `-DMUT_GBSS`) and on the new fixture `r.c.in` (with
`out.h.in` laid out as the test does). 14i then carries 14g's review fixes (merge of `stage8-14g-slopas` at
`903ecfcc`: section names refused as symbols, unreferenced undefined `.weak` symbols left
out); every file of the slopcc build stayed byte-identical and every suite above passed
again.

Local results after the merges of A and B's implementations (2026-12-13, `8bf65b36`
and `b0c3c971`), from a clean `build/`, each target as `make check` reaches it, one at
a time, in the dev container (`slopinux-dev:latest`, `build/test` on a tmpfs) unless
said otherwise:

| Target | Result |
|---|---|
| `slopas-diff` | PASS: 626 inputs (596 from `gcc -S`, 2 `.S` files, 28 code generator programs), 626 objects the same |
| `slopas-fuzz` | PASS: 12,000 inputs (915 accepted) |
| `slopld-diff` | first FAIL: it builds every `.audit-*` target of `make -pq`, and this branch's pattern rule `$(BUILD)/.audit-slopb-%` (since the review round) was taken for one, so the ELF audit ran on `build/slop/bin/%`; fixed by a static pattern rule over the two stamps (`9b89f0f7`); then PASS: 76 links, 25 runs identical (one GNU-linked run a counted SKIP under Rosetta, compared only in CI) |
| `slopld-test` | PASS: 621 checks (3 GNU-linked runs skipped under Rosetta) |
| `sloparc-test` | PASS: 133 checks |
| `slopld-fuzz` | PASS: 400 accepted links |
| `slopcc-libc` | PASS: 320 commands, 214 files replayed, 43 names probed |
| `slopcc-libc-test` | in `slopinux-dev:latest` FAIL, as expected: Rosetta crashes every Slopinux binary (the GCC builds too); in `slopinux-dev:qemu-user` with `LIBC_TEST_SUITES` naming wrappers that run each program under `qemu-x86_64`: the slopcc pair and the GCC pair give the same `libc-test.sh` output apart from the build names (24 problems each, all from the qemu-user checks below; 112 s and 23 s); run directly, all four programs print the same five FAIL lines (`finit_module`, `getrlimit`/`setrlimit`, `close_range` and the two zone-file checks of a run from `/tmp`, whose parent is not writable) |
| `slopcc-libc-compare` | PASS, every count as before the merges |
| `slopcc-build-check-test` | PASS: 48 cases |
| `slopcc-libc-compare-test` | PASS: 13 cases |

Also rerun because the stamp rule changed: `slopcc-diff` PASS (343 runs, 306 sources),
`slopcc-codegen-sources` PASS. `slopcc-libc-repro` is left to CI.

Local results, dev container, on the head after the merge of 14f's review round:

- `slopcc-libc` PASS (above); `slopcc-build-check-test` PASS (48 cases since the
  `--wrap` form; 36 before);
  `slopcc-libc-compare-test` PASS (13 cases).
- `slopcc-libc-compare` PASS: 104 objects, every one equal to GNU `as`'s from the same
  assembly under `as_elf.py`'s comparison; against GCC's objects the same 454 global
  symbols defined (name, binding, type, kind of section), the same 1,486 undefined, 32
  global objects of the same sizes, file-scope statics of the same names and sizes, 99
  named objects in data and read-only data with the same initial contents (bytes and
  relocation targets; since the review of `c71a9d34` file-scope statics also by
  section kind, and 160 named objects with `.bss` counted as zeros), 130 block-scope statics of the same sizes and sections.
  Differences, each accounted for: 2 constant statics GCC folds away (`static const char
  *const fmt` in `libc-test-time.c`, in both test builds; the list `FOLDED` names them,
  any other fails), 1 GCC switch table (`CSWTCH.41`, `resolv.c`), 25 GCC clones of
  local functions (`.isra`, `.part`, ...), 766 local functions GCC inlined (called in
  slopcc's code, absent from GCC's object; the comparison cannot tell these from a
  function the source lacks, as code is not compared), 188 static functions slopcc
  emits from headers and never references in the file (138 of them `slop_syscall0` to
  `slop_syscall5`); not compared: function sizes (0 in slopcc's objects), code,
  unnamed read-only data, the contents of block-scope statics, padding. The 2 archives
  have GCC's 120 members in GCC's order, and indexes of 794 entries that list the
  members in the same order with the same symbols each (within one member the order
  follows that object's symbol table and differs, for example `errno.o`: GCC
  `strerror, errno`, slopcc `errno, strerror`); the 2 programs link the same 108
  archive members and define the same 790 global symbols. The merge of 14f's review
  round changed none of these numbers.
- What the real objects reach of the points D-141 and D-142 left open: relocations
  `R_X86_64_64` (49,866), `R_X86_64_PC32` (9,100), `R_X86_64_PLT32` (8,133), no
  `R_X86_64_8` or `R_X86_64_16`; largest alignment 16; sections `.text`, `.data`,
  `.bss`, `.rodata`, `.note.GNU-stack`, `.note.gnu.property` only. None of slopld's
  refusals is reached.
- 14f's instruction forms the assembler had not been compared on, in this assembly
  (all equal to GNU `as`'s): `leaq N(%rsp)` 321, `fucomip` 146, `ucomisd` 106,
  `ucomiss` 48, `fsqrt` 10, `bsrq`/`bsfq` 6, `bswapl` 4, `fnstcw` 3, `sqrtsd` 1,
  `syscall` 1; `mulq`, `bsrl`/`bsfl` and `bswapq` do not occur in sloplibc or
  libc-test.
- libc-test locally (the host is an arm64 Mac; the container is x86-64 under Rosetta):
  under Rosetta both the GCC and the slopcc builds crash in every run (status 139), so
  they ran under `qemu-x86_64` (image `slopinux-dev:qemu-user`). The default run of
  each build: the GCC build and the slopcc build fail exactly the same 7 checks, the
  artefacts of qemu-user (four `access` permission checks, `finit_module`,
  `getrlimit`/`setrlimit`, `close_range`), with byte-identical standard output and
  error, in both the default and the debug-allocator build. Before the 14f merge,
  through `scripts/tests/libc-test.sh` (every run; a copy with a 600 s run limit) each
  run of both builds gave byte-identical output, 24 problems for each pair of builds,
  all from those 7 checks plus the environment-count check that the wrapper shell
  running `qemu-x86_64` trips (it adds `PWD`); the memory-limited run is skipped for
  both (`ulimit -v` fails in that shell).
- **Time of one default run** under `qemu-x86_64`, each binary alone, the same session
  (D-145 observation O2):

  | Build | before the 14f merge | after it |
  |---|---|---|
  | GCC `-O2` | 2.0 s | 2.0 s |
  | GCC `-O0` (same sources and options otherwise) | 2.6 s | 2.7 s |
  | slopcc | 4.5 s | 4.5 s |
  | GCC `-O2`, debug allocator | 6.7 s | 6.6 s |
  | GCC `-O0`, debug allocator | 14.5 s | 14.4 s |
  | slopcc, debug allocator | 71.9 s | 33.2 s |

  The slopcc debug build was 5 times slower than GCC `-O0`'s because each 8-byte
  `__builtin_memcpy` in the debug allocator's poison check (`debug_poison_check`,
  `sloplibc/src/malloc-debug.h`, run over every freed block on every allocator call)
  was a `rep movsb` with a count of 8 inside about 43 instructions per word; 14f's
  review round made constant-size copies up to 16 bytes plain loads and stores (D-144
  choice 15), and it is now 2.3 times GCC `-O0`'s. The CI margin before that change was
  34 s of 60 s for the QEMU boot of the debug build, and 9 to 30 s since (D-145 O2).
- **An intermittent failure of the environment:** in 2 of the 9 debug-allocator runs
  timed for this round under `qemu-x86_64` (and once in the reviewer's five), three
  `getcwd` checks
  failed (`getcwd returns the buffer`, `... contains the directory name`, `... with a
  short buffer sets ERANGE`): once in the slopcc build and once in the GCC `-O0` build,
  never in a rerun of the same binary in the same directory. `getcwd` is a direct
  system-call wrapper, so the error comes from qemu-user or the bind mount, not from
  the compiled code.
- Reproducibility: before this round, two builds in different directories
  (`build/14i/r1`, `build/14i/rr2`, relative `BUILD`) gave byte-identical `start.o`,
  libraries, programs and images, and the same as `build/slop/`; the replay now repeats
  that comparison on every build.

### Bugs found in 14d to 14h

None in the build of sloplibc and libc-test. When the branches met, `slopas-diff`
(14g's comparison, which assembles the run-test corpus of 14d–14f once it exists)
failed on 2 of its 626 inputs (624 objects equal to GNU `as`'s), both an interface
question between D-140/D-144 and D-142 rather than a defect of one side: `longnames` (a
line longer than slopas's 65,536 bytes) and `asm` (a 32-bit address register in an
`__asm__` template). They were D-145's questions A and B; the owners decided them on
2026-12-13 (slopas without a line limit; slopcc refuses a narrow address register in
`__asm__` and the run test uses a 64-bit one), implemented on 14g and 14f and merged
here, and `slopas-diff` passes on all 626 inputs. One limit of a test tool was seen: `tests/slopcc/linkmap.py` (14h) cannot parse a
GNU ld map of a link with `-u SYMBOL` (the member line names the symbol alone); no
build uses `-u`, and the negative test avoids it.

### Not done in 14i

- The slopcc builds using `slopcc -c` instead of two commands per C file (D-145 choice
  2): the build check's forms, its replay (which would have to hash and place `slopas`
  beside `slopcc`) and everything that reads the kept `.s` files would change.
- Every other component and the UBSan builds with slopcc's tools (14j, 14k).

## 16. Trap-on-undefined-behaviour instrumentation (14k)

**State (2026-12-20):** implemented on its branch (`stage8-14k-slopcc-ubsan`, PR #218
against `main`, which it contains at `ff3bf590`, with 14j, the thread library and the thread
features of D-200; D-150). The slopcc build (§15, §17) also makes sloplibc's and every C
component's UBSan builds with `UBSAN_FLAGS`, and their suites run on them, in CI with 14j's
suites ("The UBSan builds and suites of the slopcc build"). On these builds `ubsan-trap`
passes (its probes trap, one inside sloplibc, with no sanitizer runtime), slopcrypto's
branch audit passes with slopcc's reviewed list, and no check traps in a slopcc-built
program where GCC's does not. Its acceptance test (§2) waits for slopsh's three small-stack
tests, left out by name here and run on the `-O1` build since 14l ("What is open"). There is no check for
a missing return value, by the owners' decision of 2026-12-19, which also corrected the plan
row (D-150). §15 is 14i's.

`slopcc -S`, `-c` and `--dump-ir` with the project's `UBSAN_FLAGS`
(`-fsanitize=undefined,float-cast-overflow -fsanitize-trap=all`) add a check before
every operation whose behaviour C17 leaves undefined for some operands, of the kinds
GCC's `-fsanitize=undefined` and `-fsanitize=float-cast-overflow` check. A failing
check executes `ud2`, as GCC's `-fsanitize-trap` does: the program stops with SIGILL
(status 132 from a shell, -4 from Python's `subprocess`), with no runtime library and
no message. Without the options the output is byte for byte what it was (321 real
source runs compared with the 14f compiler).

The checks were written from C17 and GCC's documentation of each `-fsanitize=` option
(the GCC manual's "Program Instrumentation Options"; the development container has no
copy of the manual, so the list below is from the agent's knowledge of it), and every
point where the two leave a choice was settled by measuring GCC 16.2.1 itself with
`UBSAN_FLAGS` (the case programs keep GCC's outcome beside each case).

### Options

| Option | slopcc |
|---|---|
| `-fsanitize=undefined`, `-fsanitize=float-cast-overflow`, or both in one comma-separated list | selects the checks; requires `-fsanitize-trap=all` |
| `-fsanitize-trap=all` | required with the above; alone it selects nothing (as with GCC) |
| any other `-fsanitize=` item (`address`, `shift`, `bounds-strict`, `float-divide-by-zero`, an empty item, ...) | usage error, status 2: `slopcc: sanitizer not supported: slopcc implements only -fsanitize=undefined and -fsanitize=float-cast-overflow, with -fsanitize-trap=all (docs/slopcc/README.md §16): ITEM-LIST` |
| any other sanitizer option (`-fno-sanitize=...`, `-fsanitize-trap=undefined`, `-fsanitize-recover...`, `-fsanitize-coverage=...`, `-fsanitize-undefined-trap-on-error`, ...) | usage error, status 2: `slopcc: sanitizer option not supported: ...` |
| `-fsanitize=...` without `-fsanitize-trap=all` | usage error: slopcc has no sanitizer runtime library |

The options are accepted in every mode (`-E`, `-fsyntax-only`, ... ignore them), so a
build can pass `UBSAN_FLAGS` to every slopcc command as it does to GCC (D-150 choice 3).

### The checks

The checks `-fsanitize=undefined` enables in GCC 16 for C, and
`-fsanitize=float-cast-overflow`:

| GCC check | C17 | slopcc | What is checked, or why not |
|---|---|---|---|
| `signed-integer-overflow` | 6.5p5 | yes | `+ - *` and unary `-` of signed `int`, `long` and `__int128` (after the integer promotions, 6.3.1.1p2: narrow types are promoted, so `short` and `char` arithmetic is `int` arithmetic), also in `++`, `--` and compound assignment; `INT_MIN / -1` and `INT_MIN % -1` (6.5.5p6). Unsigned arithmetic wraps (6.2.5p9) and is never checked. The overflow builtins keep their meaning (they never trap) |
| `shift` (`shift-exponent`, `shift-base`) | 6.5.7p3-4 | yes | a count that is negative or not below the width of the promoted left operand, taken at its own value and type (`x << 4294967296L` traps); a left shift of a negative signed value, or one whose result is not representable (`1 << 31`; `1u << 31` is fine) |
| `integer-divide-by-zero` | 6.5.5p5 | yes | `/` and `%` of every integer type, `__int128` included |
| `unreachable` | GCC | yes | reaching `__builtin_unreachable()` (D-144 choice 5 left it to 14k: with the checks it is `ud2`; without, it still emits nothing) |
| `null` | 6.5.3.2p4 | yes | the pointer of `*p`, `p->m` and `p[i]` (the address `p + i`) when the object is accessed or a member designated (`&p->m` too, as GCC); not `&*p` or the decay of `*p` (D-150 choice 7), nor an address constant from a constant pointer, the `offsetof` idiom `&((struct s *)0)->m` (choice 10) |
| `alignment` | 6.3.2.3p7 | yes | the same pointers, against the alignment of the type accessed (the structure's for `p->m`); a packed structure has alignment 1. A conversion alone is not checked (GCC does not either) |
| `bounds` | 6.5.6p8, J.2 | yes | an index of an array of known size (declared, a member, a compound literal, a string literal, `*p` of a pointer to an array): `0 <= i < n`, or `i <= n` directly under `&` and where the indexed element is an array that decays; the index at its full value (`a[(unsigned)-1]` and `a[(__int128)1 << 64]` trap). A trailing array member reached through a pointer is not checked (GCC's rule, D-150 choice 2) |
| `bool` | 6.2.6.1p5 | yes | a `_Bool` load of a byte other than 0 and 1 (D-150 choice 5) |
| `pointer-overflow` | 6.5.6p8 | yes | `p + n`, `p - n`, `p[n]`, `&p[n]`, `++`, `--`, `+=`, `-=` and a member offset from a pointer base: the address must not wrap around (D-150 choice 4) |
| `builtin` | GCC | yes | `__builtin_clz` and `__builtin_ctz` (and `l`, `ll`) of 0 |
| `float-cast-overflow` | 6.3.1.4p1 | yes | a real floating value converted to an integer type of 8 to 128 bits (or stored to a bit-field, by assignment, compound assignment, an initializer or a compound literal: its width, 6.7.2.1p10, which is the only test then) whose integral part does not fit, and NaN and the infinities; exact at the limits (`(int)2147483647.9` is defined, `(int)2147483648.0` is not). `_Bool` takes every value (6.3.1.2). A static initializer is a constant expression: an out-of-range value there is a compile-time error (D-150 choice 11) |
| `return` | 6.9.1p12 | no | GCC checks it in C++ only. In C, reaching the `}` of a value-returning function is undefined only when the caller uses the value, which the callee cannot know. The owners decided on 2026-12-19 that slopcc has no check for a missing return value (D-150) |
| `enum` | 6.7.2.2p4 | no | GCC checks it in C++ only. In C an enumerated type is compatible with an integer type and every value of that type is a value of the enum |
| `object-size` | 6.5.6p8 | no | needs the size of the object a pointer points into, which GCC takes from its optimiser's object-size analysis; slopcc has none before 14l. GCC catches `*(arr + 4)` this way (`bounds.c.in` `arr_plus_ok`, `notchecked.c.in` `object_size`) |
| `vla-bound` | 6.7.6.2p5 | no | slopcc has no variable length arrays (`__STDC_NO_VLA__`, 14c) |
| `nonnull-attribute`, `returns-nonnull-attribute` | GCC | no | slopcc refuses the `nonnull` and `returns_nonnull` attributes (unknown attribute) and no Slopinux source uses them |
| `vptr` | — | no | C++ only |

Not part of `-fsanitize=undefined` and refused: `float-divide-by-zero` (Annex F
defines it: an infinity) and `bounds-strict`.

**Exactness.** No check fires on defined behaviour, as far as the tests reach (the
review round found and fixed one that did: a signed 1-bit bit-field, below): every case
program has negative cases next to the positive ones (the defined neighbour of every
limit: `INT_MAX - 1 + 1`, `(int)2147483647.9`, `&arr[4]`, `-1 >> 1`, `1u << 31`,
`(signed char)127 + 1` in `int`, ...), the fuzzer generates mostly defined operations
near the limits, and every real source compiles and libc-test runs with the checks
without a false trap.

**Constants.** sema folds only defined operations (D-113); an undefined one where no
constant expression is required (`int x = 1 << 32;` in a function) is evaluated at run
time and traps. GCC folds `+ - *` overflow of constants silently and traps the rest
(D-150 choice 1).

### Where slopcc and GCC differ (both with `UBSAN_FLAGS`)

| Case | slopcc | GCC | Why |
|---|---|---|---|
| `int x = 0x7fffffff + 1;` (and `-`, `*` of constants, in a comma expression) | trap | no trap | GCC folds the constant overflow; D-150 choice 1 |
| `arr[(__int128)1 << 64]` | trap | no trap | GCC narrows the index to 64 bits before its check, a miss |
| `*(arr + 4)` with `arr` declared `int arr[4]` | no trap | trap | GCC's `object-size`, not implemented |
| `__int128` division and conversions from floating types | checked | not compared | GCC calls libgcc (`__divti3`, `__fixdfti`), which no Slopinux program may link (D-144 choice 14) |
| `&m[i][0] - &m[0][0]`, `&a[i] - &a[0]`, `&a[i] == &a[0]` with `i` out of the range `&` allows | trap | no trap | GCC's front end folds the difference or comparison into a number before it checks the index; the same addresses used as values trap in both (D-150 choice 9) |
| `&((struct s *)0)->a[i]` (a variable index in the `offsetof` idiom) | trap | no trap | only a designator of members and constant indexes is an address constant that slopcc leaves unchecked like GCC (D-150 choice 10) |
| the pointer of an `__atomic_*` builtin, and of an `_Atomic` object read or assigned as `*p`, null or misaligned | trap | no trap (a null pointer is a SIGSEGV) | GCC's sanitizer does not look at the atomic builtins, and turns `*p` of an `_Atomic` type into one first; D-150 choices 21 and 22 |
| an `_Atomic _Bool` whose byte is 2, read | trap | no trap | the same; D-150 choice 22 |
| `*(long *)((char *)q + 1)` with `q` aligned (a constant offset) | trap | no trap | GCC moves the offset into the access and tests `q` alone, a miss (found 2026-12-20) |
| `static struct bf s = { .u3 = 9.0 };` (out of a bit-field's range) | compile-time error | warning, saturated value | a static initializer is a constant expression (D-150 choice 11) |

### The thread features with the checks

Since 2026-12-20 (14j with D-200 merged). What GCC 16.2.1 does was measured with
`UBSAN_FLAGS` in the dev container, case by case (`tests/slopcc/ubsan/thread.c.in`, 40
cases with GCC's outcome beside each). No new kind of check was added.

| Feature | GCC's `UBSAN_FLAGS` | slopcc's |
|---|---|---|
| the six `__atomic_*` builtins | no check of the pointers; the operands are checked as expressions | the object's pointer, and the expected value's of a compare-exchange, checked for null and alignment just before the access (D-150 choice 21); the operands as expressions |
| `__atomic_add_fetch`, `__atomic_sub_fetch` past the type's limits | no trap: they wrap, as C17's `atomic_fetch_add` does (7.17.7.5p3) | no trap (choice 21) |
| `_Atomic` object read or assigned | a declared object and a member `p->a` as any object (the pointer of `p->a` is checked); the pointer of `*p` and the byte of an `_Atomic _Bool` are not | as any object of the type, `*p` and the `_Bool` byte included (choice 22) |
| `_Thread_local` object | as any declared object: indexes, arithmetic, `_Bool` loads | the same (choice 23) |
| `__builtin_thread_pointer` | none; its value is an ordinary pointer | the same (choice 24) |
| `__builtin_trap` | `ud2`, with and without the options | the same; it is no check (choice 25) |
| `__asm__` at file scope | none | the same (choice 26) |

### IR and code generation

| IR | Meaning | x86-64 |
|---|---|---|
| `trap` (`IR_TRAP`, also `__builtin_trap`'s; it does not end a block, D-144 choice 26, but a block may end in it) | stop: the function's trap block, or `__builtin_unreachable` | `ud2` |
| `vN:t = add.trapv vA, vB -> Bk` (also `sub`, `mul`, `neg`; I32 and I64) | the operation, then to block `Bk` (the trap block) on signed overflow | the instruction, then `jo .LBk` |

Every other check is ordinary IR: a `brcmp` to the trap block, with the block where the
operation is defined placed right after it. `lcheck.c` has the checks; `lexpr.c`
(conversions, arithmetic, shifts, `++`/`--`, compound assignment, pointer arithmetic),
`lmem.c` (indexes, `*`, `->`, member offsets, `_Bool` loads) and `lbuiltin.c` call them.
The 128-bit checks: `+` traps when `(a ^ r) & (b ^ r)` is negative, `-` when
`(a ^ b) & (a ^ r)` is, `*` on the magnitudes (both high halves nonzero, the high half
of the cross product nonzero, a carry out of 128 bits, or a product above 2^127 - 1, or
2^127 for a negative result), unary `-` when the value is the minimum.

### What slopcc emits: the additions of 14k

Two instruction forms, both only with the options (every real source, the case programs
and the run-test corpus compiled with and without them, all forms compared):

| Form | Encoding note |
|---|---|
| `ud2` | `0f 0b` |
| `jo .LBn` | a conditional jump like the others of §10 "Branches" (GNU `as` relaxes `70 rel8` / `0f 80 rel32`); `.LBn` is a block label of the same function, the trap block after its last block |

No directive, relocation or operand form is new.

For a floating store to a bit-field, check the original floating value even
when conversion to the backing type folded. An explicit cast to an integer
instead leaves an integer store. `_Generic` preserves the selected field's
width and passes address-only context through nested selections: `&*p` may
cancel and `&a[n]` may be one past, but a load still needs the access checks.
An address constant from a null pointer (the `offsetof` idiom) is recognized through
`_Generic` as well.

### Tests

| Suite | What it checks |
|---|---|
| `slopcc-ubsan-test` | `tests/slopcc/test_ubsan.py`: the options (accepted, the items as separate options, `-fsyntax-only`, `-fsanitize-trap=all` alone, 15 refused option lists with their messages, status 2 and no output file); five IR dump cases (`ir-arith`, `ir-memory`, `ir-bitfield`, `ir-object`, `ir-atomic`, checked by hand); 14 case programs, one per check plus `constant`, `notchecked` and `thread` (the thread features, above), and `float-bounds`, generated by the script: every float-to-integer bound (bit-fields of 1 to 31 bits, signed and unsigned, `int`, `unsigned`, `long`, `unsigned long` and, slopcc only, the 128-bit types, from `float`, `double` and `long double`) on both sides of both bounds, the bound itself where the format holds it, 815 cases. 1,395 cases in all, each built three ways (slopcc with the flags, slopcc without them, GCC with `CFLAGS` and `UBSAN_FLAGS`) and every case run in its own process: slopcc's outcome with the checks, without them, and GCC's must be the expected ones (739 traps, 655 runs to completion, 1 SIGSEGV that the check rightly lets through; GCC differs on 30 cases with the reason beside each, 36 cases are not built by GCC because they need libgcc); slopcc and slopcc-ubsan give the same assembly; 4,289 checks |
| `slopcc-ubsan-fuzz` | `tests/slopcc/ubsan_fuzz.py`: below |
| `slopcc-ubsan-sources` | `tests/slopcc/ubsan_sources.py`: every real source with and without the flags, and the size cost (below) |
| `slopcc-ubsan-libc` | `tests/slopcc/ubsan_libc.py`: libc-test's UBSan build compiled by slopcc (below) |
| `slopcc-run-test` | gains four lines in `int128` for an `__int128` index and pointer offset (the 14d bug below) |

**How the programs that trap are run** (`tests/slopcc/childrun.py`, used by
`test_ubsan.py`, `ubsan_fuzz.py` and `ubsan_libc.py`). A process that dies of SIGILL
makes the kernel produce a core dump if it may, and is not reaped until the dump is
written or a `core_pattern` pipe handler (apport, systemd-coredump) has taken it,
which costs from milliseconds to seconds per crash. The first CI run of these suites
spent 19 min 43 s in `slopcc-ubsan-test` (about 2 s per trapping run, serially) and
six runs exceeded the 30 s limit: the case programs ran with the CI container's core
limit, where the project's shell suites run every crashing child under `ulimit -c 0`.
Now: the generated `main()` first makes the process non-dumpable
(`prctl(PR_SET_DUMPABLE, 0)`, `ubcase_no_core()` in `ubcase.h`), so the kernel produces
no dump and starts no handler whatever the limit; the harness also sets `RLIMIT_CORE`
to 0 in the child and gives it `/dev/null` as stdin; the 30 s limit covers the program's
own run only, and a run that exceeds it is reported as `timeout after S s`, never as a
status (`run()` of the three scripts gives `childrun.TIMED_OUT` with that message). Each
suite prints its number of program runs, their total and slowest time, and the host's
`core_pattern` and inherited core limit. Measured in the container (whose kernel writes
a plain `core` file): 300 trapping runs took 1.5 s with the core limit 0 and 15.4 s with
it unlimited, and 1.2 s unlimited once the programs made themselves non-dumpable; the
old harness ran `slopcc-ubsan-test` in 49 s with cores allowed, the new one in 22 s (its
1,391 program runs in 4.8 s).

**The differential fuzzer** (`tests/slopcc/ubsan_fuzz.py`, its docstring): generated
programs of cases, each one operation on operands read through volatile objects, drawn
mostly from the edges of their types: `+ - *` and unary `-` on `int`, `long`,
`__int128` and the unsigned types (also as compound assignment and `++`/`--`), the
narrow types promoted, `/` and `%`, shifts with counts of three types, conversions of
`float`, `double` and `long double` to every integer type of 8 to 64 bits and to
bit-fields of 1 to 31 bits, indexes of declared arrays (accesses and addresses), and
pointer arithmetic near both ends of the address space. Whether each case is undefined
is computed in Python from the values by C17's rules, so the expected outcome is known
by construction, and slopcc's build and GCC's must both give it. Default run: seed 1,
24 programs of 48 cases (1,152 cases: 406 undefined, 746 defined); seeds 1 to 9 were
run (10,368 cases), all passing once one generator error was fixed (seed 3: the
generator had taken `unsigned short x *= y` as never undefined, but it is computed in
`int`; both compilers rightly trapped); after the review round's fixes seeds 1 to 9
pass again, 31 to 46 s each.

What the fuzzer cannot see, and why (the review's mutants that it missed at seed 1, all
killed by `slopcc-ubsan-test`): a constant shift count (M1: every operand is read
through a volatile object, so no count is a constant); null and misaligned pointers
(M6, M7), union members (M10), `&*p` and the decay of `*p` (M15): no generator
dereferences a computed pointer, uses a union or takes such an address; `p--` (M11):
the pointer cases are `p + n` and `p - n`; the signedness of a bit-field in compound
assignment (M13): its bit-field cases are plain assignments; a 128-bit product whose
operands both have a nonzero high half (M14): the edge values rarely give such a pair
on which every other test of the product passes. The fuzzer's part is the arithmetic
near the edges, where it found nothing the case programs missed.

### Real sources and size

`slopcc-ubsan-sources`: all 394 runs (every C source with each of its option sets)
compiled with and without `UBSAN_FLAGS` and assembled by GNU `as`, 0 failed (2026-12-20);
slopcc-ubsan gives the same instrumented assembly. `.S` files are left out: `slopcc -S`
takes none, and they are preprocessed without the options (D-150 choice 13). The
instrumented output is larger by:

| Measure | Plain | Instrumented | Cost |
|---|---|---|---|
| lines of assembly | 2,347,084 | 3,102,455 | +32.2% |
| bytes of `.text` (GNU `as`) | 6,051,834 | 10,344,249 | +70.9% |

The bytes grow faster than the lines because most checks jump to the trap block at the
end of the function, too far for `jcc rel8` in large functions, and a 64-bit limit
needs a `movabsq`. The largest growth is in `sloplibc/src/lines.c` (+230.5%),
`slopcc/sstmt.c` (+221.8%), `slopcc/cgen.c` (+207.8%), `slopgfx/fb.c` (+194.0%) and
`slopgfx/surface.c` (+193.0%): code made of small accesses through pointers. (On
2026-12-13, 321 runs: +25.7% of the lines and +63.8% of the bytes. slopcc's own sources
are part of the corpus, so the figures move with it.)

### libc-test's UBSan build

`slopcc-ubsan-libc`: libc-test's 21 sources compiled by slopcc with `UBSAN_FLAGS`
(twice: the default and the debug allocator's build, `-DSLOP_MALLOC_DEBUG=1`, as the
Makefile does), linked against GCC's UBSan sloplibc (`libsloplibc-ubsan.a`,
`libsloplibc-ubsan-debug.a`) and, in a second pair, against copies of those archives
whose 59 C members (60 with the debug allocator's `malloc.c`) are slopcc's UBSan
builds too. Each pair runs through `scripts/tests/libc-test.sh` itself, beside GCC's
UBSan builds, and every output file of every run (no arguments, arguments, stderr
order, the stdin `fread`, exit, atexit, abort) must be byte for byte GCC's.

Results (the development Mac runs x86-64 programs under Rosetta, which cannot run GCC's
libc-test, so libc-test ran under `qemu-x86_64` in the container, `RUNNER`, with
`build/test` on a tmpfs inside the container): slopcc's builds fail exactly the checks
GCC's own build fails under the emulator (`close_range`, `finit_module`,
`getrlimit`/`setrlimit`: qemu-user artefacts; the environment check, because the
`RUNNER` wrapper's `sh` adds `PWD`) and nothing else, in both pairs and with both
allocators: PASS, 396 checks (a run of the suite takes about 6.5 minutes there). Each
build alone, under the emulator: GCC's 1.2 s (UBSan 1.4 s) and 14.7 s with the debug
allocator; the all-slopcc builds 4.1 s and 56 s with the debug allocator (slopcc does
not optimise, and every check of sloplibc runs). 56 s is close to `libc-test.sh`'s
60-second limit per run, and one of two runs of the suite exceeded it in one mode
(status 124, everything else equal); on x86-64 (CI) no emulator is involved and the
builds take a fraction of that. The first measurements, on Docker Desktop's bind mount
of the Mac worktree, were slower (133 s for that build) and showed four failing `access`
checks and, once, "getcwd with a short buffer sets ERANGE". Both are artefacts of the
bind mount: Linux's `getcwd` returns ENOENT before it looks at the buffer size when the
working directory's entry has been invalidated, which the file-sharing layer sometimes
does between two system calls (the reviewer reproduced it in 23 of 2,000 iterations
under Rosetta and 18 of 1,000 under qemu-user on the bind mount, none on container-local
storage); neither appears on the tmpfs, and neither can on CI. How a trap shows: SIGILL
is status 132 (signal 4) under both Rosetta and qemu-user; a SIGSEGV makes `qemu-x86_64`
hang under Rosetta, so the case programs and the fuzzer run directly under Rosetta,
where SIGSEGV is status 139.

### Mutation check

Each mutant was applied alone to 14k's code, slopcc rebuilt, and `slopcc-ubsan-test`
run, then, if it passed, `slopcc-ubsan-fuzz` with 8 programs (the script lives outside
the tree). 43 mutants; five first versions did not compile (a variable left unused
under `-Werror`) and were replaced by versions that do.

| Mutant | Fate |
|---|---|
| lcheck: 32/64-bit signed `+ - *` without the overflow trap (`trapv` 0) | killed: `slopcc-ubsan-test`, first failure `slopcc the flags instrument the addition (jo to a ud2)` |
| lcheck: 128-bit `+`/`-` trap when the overflow word's high half is zero | killed: `slopcc-ubsan-test`, first failure `signed-overflow add_i128_carry_ok (trap, expected ok)` |
| lcheck: 128-bit `+` tests only `a ^ r` | killed: `slopcc-ubsan-fuzz`, first failure `p007 c32 (trap, expected ok)` |
| lcheck: 128-bit `-` compares the result's sign with `b`'s | killed: `slopcc-ubsan-test`, first failure `signed-overflow sub_i128 (ok, expected trap)` |
| lcheck: 128-bit `*` limit without the +1 of a negative product | killed: `slopcc-ubsan-test`, first failure `signed-overflow mul_i128_min_ok (trap, expected ok)` |
| lcheck: 128-bit `*` without the cross product's high-half test | killed: `slopcc-ubsan-fuzz`, first failure `p000 c43 (ok, expected trap)` |
| lcheck: 128-bit `*` without the carry test | **survived** at first; killed after the new case `mul_i128_carry_wraps` ((2^65 - 1) * (2^63 + 1), whose high word wraps to a small value that passes the final limit) |
| lcheck: `MIN / -1` not trapped | killed: `slopcc-ubsan-test`, first failure `slopcc ir-arith --dump-ir` |
| lcheck: division by zero not trapped | killed: `slopcc-ubsan-test`, first failure `slopcc ir-arith --dump-ir` |
| lcheck: a shift count equal to the width allowed | killed: `slopcc-ubsan-test`, first failure `slopcc ir-arith --dump-ir` |
| lcheck: a signed left shift may reach the sign bit | killed: `slopcc-ubsan-test`, first failure `slopcc ir-arith --dump-ir` |
| lcheck: unsigned left shifts tested like signed ones | killed: `slopcc-ubsan-test`, first failure `notchecked shift_unsigned_ok (trap, expected ok)` |
| lcheck: float to signed, the bound -(2^(n-1)+1) itself allowed | killed: `slopcc-ubsan-test`, first failure `slopcc ir-memory --dump-ir` |
| lcheck: float to signed, 2^(n-1) allowed | killed: `slopcc-ubsan-test`, first failure `slopcc ir-memory --dump-ir` |
| lcheck: float to unsigned, -1.0 allowed | killed: `slopcc-ubsan-test`, first failure `constant float_cast_neg (ok, expected trap)` |
| lcheck: float to signed, the exact bound -(2^(n-1)+1) used only below the format's precision (`<` for `<=`) | survived: **equivalent**. At n = precision (64 bits from `long double`, or a bit-field of 24 or 53 bits) no value of the format lies strictly between -(2^(n-1)+1) and -2^(n-1), so both bounds accept the same values |
| lcheck: float to `_Bool` range-checked | survived: the test was **unreachable** (`lower_convert()` makes a conversion to `_Bool` a comparison first), so it was removed (`74523e91`) |
| lcheck: no alignment test | killed: `slopcc-ubsan-test`, first failure `slopcc ir-memory --dump-ir` |
| lcheck: alignment mask `align / 2` | killed: `slopcc-ubsan-test`, first failure `slopcc ir-memory --dump-ir` |
| lcheck: `_Bool` 1 trapped | killed: `slopcc-ubsan-test`, first failure `slopcc ir-memory --dump-ir` |
| lcheck: pointer plus an unknown nonnegative offset not tested | killed: `slopcc-ubsan-test`, first failure `slopcc ir-memory --dump-ir` |
| lcheck: pointer plus an unknown negative offset, an equal address allowed | killed: `slopcc-ubsan-test`, first failure `slopcc ir-memory --dump-ir` (with a nonzero offset the address cannot stay equal, so no run tells the two apart; the IR dump pins the compare) |
| lcheck: `&a[n]` trapped | killed: `slopcc-ubsan-test`, first failure `bounds arr_addr_past_ok (trap, expected ok)` |
| lcheck: a 128-bit index's high half ignored | killed: `slopcc-ubsan-test`, first failure `bounds index_i128_high (ok, expected trap)` |
| lcheck: trailing arrays always checked | killed: `slopcc-ubsan-test`, first failure `bounds ptr_trailing_ok (trap, expected ok)` |
| lcheck: trailing arrays of declared objects not checked | killed: `slopcc-ubsan-test`, first failure `bounds trailing_decl (ok, expected trap)` |
| lcheck: `p[i].a` with `a` trailing checked | killed: `slopcc-ubsan-test`, first failure `bounds ptr_trailing_index_ok (trap, expected ok)` |
| lcheck: a non-trailing member's inner trailing array treated as flexible | killed: `slopcc-ubsan-test`, first failure `bounds ptr_inner_member (ok, expected trap)` |
| lmem: `&*p` checked | killed: `slopcc-ubsan-test`, first failure `alignment ptr_to_array_decay_ok (trap, expected ok)` |
| lmem: `p->m` not checked | killed: `slopcc-ubsan-test`, first failure `alignment arrow (ok, expected trap)` |
| lmem: `&p[i]` checked for null and alignment | killed: `slopcc-ubsan-fuzz`, first failure `p006 c44 (trap, expected ok)` |
| lmem: a member's offset from a pointer not tested for wrap | killed: `slopcc-ubsan-test`, first failure `pointer-overflow member_wrap (ok, expected trap)` |
| lmem: `_Bool` loads not checked | killed: `slopcc-ubsan-test`, first failure `slopcc ir-memory --dump-ir` |
| lmem: an index of an array reached through a pointer, no wrap test | killed: `slopcc-ubsan-test`, first failure `pointer-overflow member_array_wrap (ok, expected trap)` |
| lexpr: `p - x` checked as `p + x` | killed: `slopcc-ubsan-test`, first failure `pointer-overflow sub_wrap (ok, expected trap)` |
| lexpr: `++`/`--` of a signed value not checked | killed: `slopcc-ubsan-test`, first failure `signed-overflow inc_int (ok, expected trap)` |
| lexpr: unary `-` not checked | killed: `slopcc-ubsan-test`, first failure `constant neg (ok, expected trap)` |
| lexpr: compound assignment to a bit-field, width not checked | killed: `slopcc-ubsan-test`, first failure `float-cast bitfield_compound (ok, expected trap)` |
| lexpr: unary `&` treated as an access | killed: `slopcc-ubsan-test`, first failure `alignment addr_star_ok (trap, expected ok)` |
| lexpr: array decay treated as an access | killed: `slopcc-ubsan-test`, first failure `alignment ptr_to_array_decay_ok (trap, expected ok)` |
| x86: `jo` emitted as `jno` | killed: `slopcc-ubsan-test`, first failure `slopcc the flags instrument the addition (jo to a ud2)` |
| lbuiltin: `clz`/`ctz` of 0 not trapped | killed: `slopcc-ubsan-test`, first failure `builtin clz_zero (ok, expected trap)` |
| main: `-fsanitize` without `-fsanitize-trap=all` accepted | killed: `slopcc-ubsan-test`, first failure `slopcc refuses -fsanitize=undefined` |

**The review round's mutants** (`build/k/mutate5.py`, outside the tree; same procedure,
13 mutants of the fixes and coverage cases below; three first versions did not compile
under `-Werror` and were replaced by versions that do): all killed.

| Mutant | Fate |
|---|---|
| float bound: -(2^k + 1) built as -2^k | killed: first failure `slopcc ir-bitfield --dump-ir` |
| float bound: the + 1 lost for k = 0 (the reviewed defect) | killed: `float-cast bitfield1_f_m1_ok (trap, expected ok)` |
| float bound: 2^128 built as 2^127 | killed: `float-bounds f_u128_3_ok (trap, expected ok)` |
| initializer of a bit-field: no width test | killed: `slopcc ir-bitfield --dump-ir` (and the `init_*` cases) |
| bit-field store: the declared type tested again | killed: `slopcc ir-bitfield --dump-ir` |
| bit-field compound assignment: the declared type tested again | killed: `slopcc ir-bitfield --dump-ir` |
| address constants checked | killed: `null offsetof_member (trap, expected ok)` |
| an address with a variable index taken as constant | killed: `null const_null_var_index (ok, expected trap)` |
| every cast pointer taken as constant | killed: `null cast_null_member_addr (ok, expected trap)` |
| an element of a declared array not marked inside its object | killed: `slopcc ir-object --dump-ir` |
| an element reached through a pointer marked inside an object | killed: `slopcc ir-object --dump-ir` |
| 128-bit `+` overflow word with OR (the reviewer's M3) | killed: `signed-overflow add_i128_mixed_ok (trap, expected ok)` |
| 128-bit `-` overflow word with OR | killed: `signed-overflow sub_i128_cross_zero_ok (trap, expected ok)` |

The reviewer's own 16 mutants (M1-M16, in the review report): `slopcc-ubsan-test`
killed all but M3 (false traps on 128-bit sums of operands of different signs, which
no case had: now killed, above) and M16, which is equivalent (the signedness of `++`
taken from the unpromoted type: a promoted narrow type never overflows `int`). Which
of them the fuzzer cannot see is under "The differential fuzzer".

### The review round

An independent review of the branch at `e57c6c82` found, each now fixed test first
(the failing cases committed before the fix):

| Finding | Fix |
|---|---|
| **False trap:** a floating value stored to a signed 1-bit bit-field trapped for every value in (-2, -1], -1.0 included. The bound -(2^k + 1) was built by setting a bit of the encoding; for k = 0 that bit was already set (127 and 1023 are odd; bit 63 is the 80-bit format's explicit integer bit), so the bound was -1.0 | the bounds are computed with sfval.c's exact arithmetic (`a8b422bb` cases, `ab8b145c` fix); the generated `float-bounds` program checks every bound of every width and format on both sides; no other constant of the checks was built from an encoding |
| **Missed trap:** the width test of a bit-field in initializers and compound literals (`{ .u3 = d }`, `{ d, 0 }`, `(struct bf){ .u3 = d }`) | `lower_auto_init()` applies it (`b875db8d`, `5af22c7c`); designated, positional, nested and array initializers and compound literals have cases; static initializers: D-150 choice 11 |
| **Difference from GCC, `&m[N][j]`:** GCC traps the same addresses as slopcc wherever they are used; it does not trap only where it folds an address difference or comparison | cases (`0b1b503c`), D-150 choice 9, the difference table |
| **Difference from GCC, the `offsetof` idiom** `&((struct s *)0)->m` | not checked, as GCC folds it (`14128209`, `0bfe0071`), D-150 choice 10 |
| needless wrap-around test of a member of a declared array element (`t[1].b`), which also lost the symbol's direct addressing | the constant index keeps the object's addressing, an element of a declared array is marked inside its object (`b71e3c50`, `c5b932c2`) |
| a floating value stored to a bit-field range-tested twice (width, then declared type) | the width only (`ac94436d`, `9f3d9ecb`) |
| the `return` row of the acceptance test met only by an argument | asked of the owners, who dropped the check on 2026-12-19 (D-150) |
| coverage: the reviewer's M3 passed `slopcc-ubsan-test` | mixed-sign 128-bit cases (`1faa7595`) |
| stale text | corrected (§7 "Locations", `ir.h`, the size figures, the libc-test results) |

The harness timeout of the first CI run is under "How the programs that trap are run".

### The UBSan builds and suites of the slopcc build

The acceptance row asks that "`ubsan-trap-run` and every UBSan suite of `make check`
(libc-test, slopbox, slopsh, sloplog, slopuser, slopcrypto, slopnet, slopinit UBSan
builds) and the UBSan QEMU suites pass with the slopcc-built UBSan binaries". 14k
extends 14i's and 14j's build for that (D-150 choices 12 to 20); the GCC build and its
UBSan builds are unchanged.

**What is built.** `make slopcc-libc` (in `make check`) runs the same driver
(`scripts/slopcc-build.py`) on the same makefile (`scripts/slopcc-libc.mk`), which now
also has a rule for every UBSan object of the GCC build of a C component: the same
source, the same `-I`/`-D` options, and the project's `UBSAN_FLAGS` as the Makefile
passes them to GCC (`SLOPB_UBSAN_FLAGS="$(UBSAN_FLAGS)"`), under `build/slop/obj/ubsan/`.
From them it archives `libsloplibc-ubsan.a`, `libsloplibc-ubsan-debug.a` and
`libslopcrypto-ubsan.a` and links, with the GCC build's link inputs in its order, the
21 UBSan programs `libc-test-ubsan`, `libc-test-ubsan-debug`, `malloc-debug-ubsan`,
`ubsan-trap`, `slopcrypto-test-ubsan`, `ratelimit-test-ubsan`, `journal-fuzz-ubsan`,
`slopgfx-ubsan`, `slopgfx-test-ubsan`, `slopsh-ubsan`, `slopsh-fault-test-ubsan` (with
the four `--wrap` symbols), `slopinit-ubsan`, `slopctl-ubsan`, `sloplogd-ubsan`,
`slopbox-ubsan`, `slopuser-ubsan`, `slopuser-test-ubsan`, `login-ubsan`,
`login-verify-ubsan`, `passwd-ubsan` and `passwd-test-ubsan`; `slopnet-parser-test` and `resolv-test` are now the GCC build's
UBSan programs too (choice 15). Each gets the ELF audit, the four account tools also
the test-hook check. On 2026-12-13: 1,585 recorded commands (230 of them `slopcc -S`
with `UBSAN_FLAGS`; 849 before 14k), all 1,092 files reproduced by the replay, 172 s
for the build in the dev container.

On 2026-12-20, with `main`'s thread library, graphics and network changes from 14j:
1,848 recorded commands (294 `slopcc -S`, 270 `slopcc -S` with `UBSAN_FLAGS`, 8
`-E -P`, 572 slopas, 6 sloparc, 60 slopld, 638 mkdir), 558 source files hashed and
copied, all 1,270 files reproduced by the replay; no refusal by slopcc, slopas or
slopld. The rules derive the UBSan objects from the GCC build's own lists, and the
result is the same set: 274 UBSan objects, each with the source and the `-I`, `-D` and
`-U` options of the GCC command for the same path (compared with `make -nB`, 572 of 572
compiles of both kinds). 42 of them are new since 2026-12-13:
  - sloplibc, 11: `thread-start.o` and `sigreturn.o` (from `.S`), `mutex.o`, `netdb.o`,
    `paths.o`, `pthread.o`, `pthread-attr.o`, `static-tls.o`, `thread.o`,
    `thread-keys.o`, `userdb-storage.o`;
  - libc-test, 4 in each of its two builds: `libc-test-fork.o`, `-keys.o`, `-pthread.o`,
    `-thread.o`;
  - slopgfx, 18 (`app`, `automation`, `bench`, `channel`, `client`, `counter`, `demo`,
    `desktop`, `keys`, `kms`, `palette`, `peer`, `pty`, `scene`, `seat`, `slopui`,
    `surface`, `terminal`) and its test's `lifecycle.o`;
  - slopnet, 4 that its parser test now links: `addr.o`, `config.o`, `link.o`, `route.o`.

The 20 UBSan programs are the same; `libc-test-ubsan` and `-ubsan-debug` are linked with
`--wrap=free` as GCC's are. The programs `main` added (`slopfetch`,
`slopbox-find-race-test`, `thread-fault`, `login-tty-survivor`) have no UBSan build in
GCC's build either.

*14j merged again (2026-12-20, `f0bea241`: the classes of nested packed members, §14, and
`main` at `69735db1`).* The compiler changes nothing in this build: the sources from before
the merge, built with the new slopcc, give all 572 assembly files, 572 objects, 6 archives
and 60 programs byte for byte, the 274 UBSan objects among them. The merged build differs
in four objects, `tests/slopgfx/gfx-test.o` plain and UBSan and the UBSan
`tests/slopnet/parser-test.o` and `tests/sloplibc/resolv-test.o`, and in the four programs
linked from them, because `main` changed those three sources. The counts above stay, but
for one more source file (559).
`slopcc-libc-compare` passes with the same counts and no new entry. On this tree
`slopcc-diff` has 394 runs of 353 sources (3,914,618 tokens; the new one is 14k's
`lcheck.c`), `slopcc-sema` 394 runs with 9,477 items equal to GCC's, `slopcc-codegen-sources`
394 runs (2,347,595 lines of assembly) and `slopld-diff` 79 links (354,955 relocations exact,
20,308,210 bytes).

**What stays outside** (the owners' decision of 2026-12-19, D-150 choice 14; GCC's build
covers these 14 programs): the compiler's own tools `slopcc-ubsan`, `slopas-ubsan`,
`slopld-ubsan`, `sloparc-ubsan` and their fuzzers `slopcc-pp-fuzz`, `slopcc-parse-fuzz`,
`slopcc-sema-fuzz`, `slopas-fuzz`, `slopld-fuzz`; the allocator's test programs
`malloc-test-ubsan` and `malloc-test-ubsan-debug`; the Rust test programs
`sloptls-test-ubsan`, `sloptls-trace-ubsan` and `spam-https-test-ubsan`. (GCC links 36
programs with UBSan objects and the slopcc build the other 22.)

**The form.** The driver's `slopcc -S` form takes the two words of `UBSAN_FLAGS`,
`-fsanitize=undefined,float-cast-overflow -fsanitize-trap=all`, both, in that order,
directly after `-S`, and nothing else of the kind; the `-E -P` form takes neither (the
UBSan `start.o` and the other `.S` members are preprocessed without them, choice 13).
`slopcc-build-check-test` has a passing case and eleven failing ones: either word
alone, the other order, after or around the `-I`/`-D` options, twice,
`-fsanitize=undefined` alone with the trap option, `-fsanitize=address`, the two as one
word, a third sanitizer option, and the pair on `-E -P` (64 cases; the passing case
failed before the driver change). Since the review of this part, the form with the
words writes only below `DIR/obj/ubsan/` and the form without them never there, so a
UBSan object compiled without the checks (or a plain one with them) is refused although
slopcc takes the command; two more failing cases (66), both failing before the change.
After the merge of 14j at `b242a074`, which brings 14i's replay from a copy of the
source directories (and its four cases: 70 with 14k's), `ubsan-read-outside` shows the
two rules together: a UBSan compile that writes below `obj/ubsan/`, as the path rule
asks, but reads a header outside the source directories fails through the replay all
the same (71 cases). The source directories need no addition for the UBSan builds:
they compile the plain builds' sources with the same `-I` options, and the replay from
14j's 21 directories (484 files hashed and copied) reproduces all 1,092 files.

**The comparison.** `slopcc-libc-compare` (in `make check`) compares every object,
archive and program of the build, the UBSan ones included, with the GCC build's file of
the same path: 232 UBSan objects, 6 archives, 56 programs (the UBSan programs and the
two former plain test programs among them). GCC's UBSan objects show the same named
GCC `-O2` effects as its plain ones (14j's lists, D-149 choice 8), each listed again
under its `ubsan/` path, except three GCC's instrumented code does not have
(`four_p` in `fe25519.o`, `standard_fd_guard` in both builds of `passwd.c`; choice 18).
57 s with the GCC side up to date. Since the review of this part, two more checks
(choice 18): every UBSan object whose GCC build has a `ud2` (in `objdump -d`) must
have one in slopcc's assembly, because an object compiled without the flags has the
same symbols as an instrumented one; and each program must link
the same objects as GCC's (the maps' `LOAD` lines, relative to each build: 478), so a
plain object linked where GCC links the UBSan one fails. `slopcc-libc-compare-test` has
a passing UBSan case and one failing case for each (22 cases; both failing cases passed
the comparison before the change). Since the merge of 14j at `b242a074` the comparison
checks initial contents over both sides' named objects, and `FOLDED_GLOBAL`'s statics,
only in slopcc's object, are left out of it by object, section kind and size (D-149
choice 8): 732 named objects compared, 16 statics counted apart, 9 in the plain objects
and 7 in their UBSan twins (the entries copied under `ubsan/` by choice 18 above, with
the same kind and size; not `standard_fd_guard`, which GCC's UBSan objects keep). No
new allowance was needed: the comparison passed on the merged build unchanged. Three
cases show the copied entries hold on a twin (`folded-ubsan-listed` passes,
`folded-ubsan-kind` and `folded-ubsan-size` fail; all three fail with the entries not
copied): 36 cases with 14j's. `ubsan-trap` also checks `slopnet-parser-test` and
`resolv-test` (UBSan programs without the `-ubsan` suffix; on a copy of the GCC build
whose parser test's map names the plain sloplibc, the old script passed and the new one
fails). `slopcc-libc-repro` (choice 19) compares the UBSan files of two clean builds
too, and the programs of `build/slop/bin` must be exactly the Makefile's
`SLOPB_ALL_PROGRAMS` (not run here; CI runs it).

On 2026-12-20 (14j with `main` merged): 572 objects, 274 of them UBSan ones, 6 archives
with 328 members, 60 programs with the same 577 objects and 1,701 members linked; 266
UBSan objects have traps in both builds and 8 in neither. The check for a `ud2` in
slopcc's assembly now also sees one written in a `.S` file (`sigreturn.S`,
`thread-start.S`). New named entries: ten in `GCC_CALLS`, each the `memset` GCC calls to
zero an array or structure, as in the plain object of the same source (`netdb.o`;
slopsh's `complete`, `input`, `main`, `parse`, `script`; slopgfx's `desktop`, `peer`,
`seat` and its test's `lifecycle`). Two entries went: GCC's UBSan objects of
`slopauth/src/db.c` in the two test builds keep the function that calls `chown`.
`slopcc-libc-compare-test`: 43 cases; its passing UBSan case includes `netdb.o`, which
passes only through its entry.

**Which UBSan objects carry checks** (settled 2026-12-13 in the merge round; counted with
`objdump -d` over every object of `build/obj/ubsan/` and the same path under
`build/slop/obj/ubsan/`, a `ud2` mnemonic in any executable section; no object has the
bytes `0f 0b` without that mnemonic, and `ud2` is the only trap form in GCC's UBSan
objects). Of the slopcc build's 232 UBSan objects, 196 have traps in both builds, 28
only in slopcc's, 8 in neither (`start.o`, `syscall.o`, `abort.o`, `libc-test-file.o`
and `libc-test-signal.o` in both libc-test builds, `tests/slopsh/fd-faults.o`), and none
only in GCC's; GCC's build has 53 more UBSan objects, the toolchain's own, which the
slopcc build does not make (choice 14). The comparison's check covers the 196: every
object GCC instruments. The independent review's "224 instrumented by GCC" is slopcc's
count (196 + 28); its 8 match. In the 28, GCC's object has no trap because it never
needs the check, slopcc (no optimiser, no inlining before 14l) keeps it:
  - 19 objects (`at.o`, `fcntl.o`, `fs.o`, `identity.o`, `ioctl.o`, `klog.o`, `memfd.o`,
    `mman.o`, `module.o`, `namespace.o`, `prctl.o`, `process.o`, `random.o`,
    `resource.o`, `stat.o`, `statfs.o`, `sync.o`, `sysinfo.o`, `unistd.o`): their only
    check is the overflow of `-ret` after `slop_syscall_failed(ret)`, which holds only
    for `-4095 <= ret < 0`; GCC inlines that test and its range analysis removes the
    check (read in `at.o`: `at_result`'s `negq` and `jo` in slopcc's assembly, nothing
    in GCC's object);
  - `netif.o` and `slopsh/terminal.o`: checks only in static inline functions of a
    header the file does not call (`slop_cmsg_firsthdr`, `slop_cmsg_nxthdr`,
    `sh_unwinding`), which slopcc emits and GCC does not; `socket.o` has those and the
    `-ret` check;
  - `ctype.o`: `c - 'A' + 'a'` in `tolower`/`toupper`, behind `isupper(c)`;
  - `math-consts.o`, `math-pow.o`, `math-root.o`: checks in static helpers (`xp_split`,
    `ld_pow2`, `ld_exponent`, ...) that GCC inlines and folds, and on exponents GCC
    bounds;
  - `libc-test-sandbox.o` (both builds): bounds and overflow checks in `prctl_child`,
    which GCC inlines with constant indices.

**The suites.** One target per suite, `*-ubsan-slopcc`, each running the GCC build's
suite unchanged on the slopcc build's UBSan programs, told the programs as its GCC target
tells it the GCC build's (14j's variables; `MALLOC_DEBUG_BUILDS`, `USERDB_FUZZ_BINS` and
`CONFIG_FUZZ_BINS` are the ones 14k adds). Since 2026-12-20 they are in
`SLOPCC_HOST_SUITES`, so the CI job `make slopcc-components-test` runs them beside 14j's,
each with a `suite-time:` line (choice 16); `make slopcc-components-ubsan-test` runs them
alone. They work in `build/slop-ubsan/`, not in 14j's `build/slop-run/`: a suite and its
UBSan twin may use the same work files (`journal-fuzz-test.sh` removes and rewrites its
corpus). `slopsh-test-ubsan-slopcc` leaves out 14j's three small-stack tests by name,
and `slopcrypto-test-ubsan-slopcc` uses 14j's reviewed list of jumps: the audit reads the
plain objects, the same ones as in `slopcrypto-test-slopcc` (choice 27).
`userdb-fuzz-ubsan-slopcc` and `config-fuzz-ubsan-slopcc` run only the UBSan libc-test
(choice 20). 14j's `slopnet-*-slopcc` and `resolv-*-slopcc`
targets run the UBSan parser and resolver tests since choice 15. The slopinit UBSan run
of the GCC build is a QEMU suite only.

**Results of 2026-12-20**, with 14j merged, in the dev container under Rosetta (work
directories on a tmpfs, other containers busy on the machine), four suites side by side:

The last two columns are CI's, natively on x86-64 (run 50561065416 on `e0b03289`,
`suite-time:` lines, the suites side by side; plain is 14j's target of the same suite):

| Suite | Result | Time | CI, UBSan | CI, plain |
|---|---|---|---|---|
| `ubsan-trap-slopcc` | PASS | 28 s | PASS, 13 s | |
| `malloc-debug-ubsan-slopcc` | PASS | 1 s | PASS, 0 s | |
| `sloplog-test-ubsan-slopcc` | PASS | 35 s | PASS, 28 s | PASS, 24 s |
| `slopbox-test-ubsan-slopcc` | PASS | 14 s | PASS, 2 s | PASS, 2 s |
| `journal-fuzz-ubsan-slopcc` | PASS | 10 s | PASS, 11 s | PASS, 71 s (two builds) |
| `slopgfx-test-ubsan-slopcc` | PASS | 47 s | PASS, 42 s | PASS, 36 s |
| `userdb-fuzz-ubsan-slopcc`, `config-fuzz-ubsan-slopcc` | PASS | 6 s, 2 s | PASS, 5 s, 1 s | |
| `slopuser-auth-test-ubsan-slopcc` | PASS | 204 s | PASS, 187 s | PASS, 177 s |
| `slopsh-test-ubsan-slopcc`, alone (CI: beside its twin) | 180 tests, 3 left out; 2 fail, which fail with GCC's build there too | 49 s | PASS, 31 s | PASS, 31 s |
| `slopuser-test-ubsan-slopcc` | FAIL: one step over its 15 s limit | 147 s | FAIL: the same step, 84 s | FAIL: the same step, 82 s |
| `slopcrypto-test-ubsan-slopcc` | FAIL: the test program stopped at its 120 s limit | 123 s | PASS, 102 s | PASS, 89 s |
| `passwd-test-ubsan-slopcc` | FAIL: one step over its 15 s limit; the container's 2 failures (GCC's too) | 801 s | PASS, 733 s | PASS, 719 s |
| `libc-test-ubsan-slopcc` | not run here | | PASS, 422 s | |
| `slopsh-fuzz-ubsan-slopcc` | PASS with its limit raised | 211 s | PASS, 22 s (limit 90 s) | |

The CI job failed in 18 min 38 s because of `slopuser-test` alone, on both builds, in one
step: `slopuser passwd`, which must give up after waiting 1 s for a lock another process
holds, was stopped by the test's `timeout 15` (status 124). The suite's log shows both
password prompts answered ("New password: Retype new password: "), so it was computing the
password hash; the step passed on 14j's faster runs of the job (§17). It was the fixed limit
of that day, not a wrong result ("The time limits" below). `make run-tests` passed. Both
`make check` jobs failed in `slopcc-libc-test` alone (`slopcc-debug limited` stopped at 60
s, §15); among the rest `slopcc-ubsan-libc` (473 checks), `slopcc-ubsan-test`, `-fuzz` and
`-sources` and `slopcc-libc-repro` passed.

libc-test's two UBSan builds were run through `slopcc-ubsan-libc` under `qemu-x86_64`:
459 of 463 checks pass. The 4 others compare standard error with GCC's, and both sides
contain an assertion of the emulator itself (`qemu_plugin_vcpu_exit_hook`, in the thread
tests) and failures that change from run to run with it; CI runs the suite natively.

**The time limits (2026-12-20).** They answer D-150's second open question by the project's
own rule, as §17 "Time limits" does for the plain build: a limit is 4 times the slowest time
measured on the slowest supported host, rounded up to 30 s for a whole run (at least 60 s)
and to 5 s for a step (D-081), and each build has its own (D-191). Measured in the test VM
of D-070 (`qemu-system-x86_64` with TCG, 2 CPUs, 1 GB) with every limit lifted: the password
steps, `slopcrypto-test` and the fuzzers alone, the steps of `sloplog-test`, `slopsh-test`
and libc-test in runs of the whole suite, one run at a time. Every step ended with the
expected result. All of it ran on 2026-12-20 between 07:00 and 09:40 (the host's clock),
while other agents' containers used one to two and a half of Docker's four CPUs, which by
the rule counts. The VM's speed varies from session to session (GCC's
`libc-test-ubsan-debug` needed 216 s for D-191 and 96 s here), so compare these
numbers with each other and not with other sessions'.

| Limit | What it bounds | GCC's builds | Plain slopcc | Slowest of the runs, UBSan slopcc | 4 x | UBSan slopcc |
|---|---|---|---|---|---|---|
| `SLOPCRYPTO_TEST_TIMEOUT` | one run of `slopcrypto-test-ubsan` | 120 s | 1,200 s | **482.0**, 356.0, 358.9 s | 1,927.9 | **1,950 s** |
| `SLOPUSER_TEST_STEP_LIMIT` | `slopuser passwd` with the lock held: one hash and a 1 s wait | 15 s | 330 s | 88.0, **88.3**, 85.4 s | 353.1 | **355 s** |
| `PASSWD_TEST_STEP_LIMIT` | the steps of `passwd` with one hash: root's change with the lock held (85.6, 84.1, 84.3 s) and behind a stopped `passwd` (85.4, 85.0, 84.7 s); the check of the old password (83.5, 87.9, 84.2 s) | 15 s | 330 s | **87.9** s | 351.7 | **355 s** |
| `PASSWD_TEST_STOP_LIMIT` | `passwd` until it stops itself under the lock: two hashes | 20 s | 505 s | **172.6**, 170.7, 170.9 s | 690.5 | **695 s** |
| `SLOPLOG_TEST_POLL_LIMIT` | a poll of `sloplog-test` for a record or the daemon's start | 10 s | 20 s | at most 2.31 s here; **4.00** s in the plain build's runs (§17) | 15.98 | **20 s** |
| `SLOPLOG_TEST_QUERY_LIMIT` | one run of `sloplog` in `sloplog-test` | 5 s | 10 s | at most 0.76 s here; **1.32** s in the plain build's runs (§17) | 5.27 | **10 s** |
| `SLOPSH_TEST_RUN_LIMIT` | one run of the shell in `slopsh-test` | 5 s | 15 s | **6.36**, 6.00, 5.98 s | 25.4 | **30 s** |
| `SLOPSH_FUZZ_TOTAL_LIMIT` (new) | the 12,288 inputs of `slopsh-fuzz` | 90 s | no target | 68.8, **69.5** s | 278.0 | **300 s** |
| tag `slopcc-ubsan` of `libc-test.sh` (new) | one run of `libc-test-ubsan` | 60 s | 120 s | 8.2 to 23.5 s | 94.1 | **120 s** |
| tag `slopcc-ubsan-debug` (new) | one run of `libc-test-ubsan-debug` | 870 s | 2,670 s | 138 to 488.7 s | 1,954.7 | **1,980 s** |
| `SUITE_TIMEOUT` of `slopcc-ubsan-libc` | one whole `libc-test.sh` on a pair of builds | 900 s before | | 1,126, **1,292** s | 5,168 | **5,190 s** |

Every other limited step of the UBSan suites keeps its limit, which holds there:

| Suite | Slowest limited step | 4 x | Limit |
|---|---|---|---|
| `journal-fuzz-ubsan-slopcc` (no debug-allocator build) | 2.3 s | 9.0 | 90 s |
| `userdb-fuzz-ubsan-slopcc` | 15.1 s | 60.5 | 510 s |
| `config-fuzz-ubsan-slopcc` | 1.7 s | 6.7 | 90 s |
| `ubsan-trap-slopcc`, one probe | 0.1 s | 0.4 | 10 s |
| `slopsh-fuzz-ubsan-slopcc`, one input | 0.41 s | 1.6 | 2 s |
| `slopsh-test-ubsan-slopcc`, terminal | 1.05 s | 4.2 | 5 s |
| `sloplog-test-ubsan-slopcc`, its other steps | 0.32 s | 1.3 | 30 s |
| `slopnet-fuzz-slopcc`, `resolv-fuzz-slopcc` (UBSan programs since choice 15) | 8.7 s, 6.4 s | 34.7, 25.4 | 600 s |

`sloplog-test`'s two limits are the plain build's, because the slowest recorded run counts:
seven runs of the UBSan build that day needed at most 2.31 s and 0.76 s, for which 10 s and
5 s would do, but §17 has 4.00 s and 1.32 s for the same steps of the plain build on the
same host, and the UBSan build does that work and its checks as well. Five more runs passed,
but their slowest steps were not written down, and one of them was the slowest of all (82 s
for the suite instead of 48 to 55 s).

The limits of GCC's builds are unchanged and `NAME=N` overrides each in every build. The
targets pass them as the plain build's do, and `make component-limits-test` and `make
libc-test-limits` pin them. `slopsh-fuzz`'s 90 s was a constant; the variable is new and its
default is the old value. `slopcc-ubsan-libc` ran GCC's UBSan builds, its reference, under
the tags of GCC's plain builds and slopcc's under the tags of GCC's UBSan builds; each now
runs under its own build's tag, so GCC's `libc-test-ubsan-debug` there has its own 870 s
instead of the 360 s of the plain debug build. The
whole `libc-test.sh` run was measured twice on this day in the same VM: 1,126 s here (08:54
to 09:13, the pair with slopcc's libc, passed) and 1,292 s by the agent of 14m, whose
longest program run needed 421.0 s. The slower one governs.

In the dev container under Rosetta, where the limits were first met, the same steps took
(GCC, GCC UBSan, slopcc, slopcc UBSan): `slopcrypto-test` 1.6, 3.4, 81.6 and 97.5 s; one
password hash 0.4, 0.6, 11.1 and 13.3 s; `slopsh-fuzz` 162 s with GCC's and 211 s with
slopcc's UBSan build side by side, inside the new 300 s, though not 4 times (process
creation is slow there; the rule's host for these suites is the test VM, the agent's choice,
D-150).

**What a hang costs now:** a hung `slopcrypto-test` is reported after 32.5 minutes instead
of 2, a password step after 6, a `passwd` that never stops under the lock after 11.6, a
debug-allocator run of libc-test after 33, a hung `slopsh-fuzz` after 5.
A hung `libc-test.sh` of `slopcc-ubsan-libc` is stopped after 86.5 minutes. One such hang
still fits CI's job of 120 minutes; several in one run may not, and then the job's own
limit reports them.

**Results of 2026-12-13.** Run in the dev container, one suite at a time, GCC build first, with
`build/test`, `build/slop-run` and (for GCC's `sloplog-test`, whose Unix sockets do not
bind on the Docker Desktop bind mount) a `build/gcc-run` on a tmpfs: under Rosetta,
except libc-test under `qemu-x86_64` (libc-test does not run under Rosetta), whose
runs went through a two-line `sh` wrapper per program. Times are wall times of the make
target (GCC side: its own target with the variables set; slopcc side: the
`*-ubsan-slopcc` target, which adds 2 to 3 s of `verify`), after a run that built
everything; `slopcc-build.py verify build/slop` passed after the last suite.

| Suite | GCC build | slopcc build | GCC | slopcc |
|---|---|---|---|---|
| `ubsan-trap` | PASS (9 probes trap, one inside sloplibc; also checks the 3 Rust UBSan programs) | PASS (9 probes trap, one inside sloplibc; no sanitizer runtime; the 20 C UBSan programs and 3 archives trap-instrumented and linked to UBSan libraries) | 9.5 s | 10.8 s |
| libc-test, `ubsan` and `ubsan-debug` (`qemu-x86_64`) | 24 problems (the wrapper's: 4 per run) | the same 24 lines | 50.9 s | 184.9 s |
| `malloc-debug` (UBSan build) | PASS | PASS | 2.5 s | 2.9 s |
| `sloplog-test` (`sloplogd-ubsan`, `ratelimit-test-ubsan`) | PASS, 56 checks | PASS, 56 checks | 4.8 s | 14.1 s |
| `slopbox-test` (`slopbox-ubsan`) | PASS, 223 checks | PASS, 223 checks | 6.5 s | 6.6 s |
| `slopsh-test` (`SLOPSH_UBSAN=1`, 183 tests) | 2 tests fail (the container's) | 5 tests fail: the same 2 and the 3 small-stack tests (`SIGSEGV`); the `slopsh-fault-test-ubsan` tests pass | 43.0 s | 53.5 s |
| `slopuser-test` (UBSan builds) | PASS | PASS | 17.7 s | 85.4 s |
| `passwd-test` (UBSan builds) | 2 failures (descriptors 2 and 12 closed; the container's) | the same 2 | 33.6 s | 534.2 s |
| `slopuser-auth-test` (UBSan builds) | PASS | PASS | 7.4 s | 148.3 s |
| `slopcrypto-test` (UBSan build and archive) | PASS | vectors PASS; constant-time branch audit FAIL, 32 problems, line for line those of the plain slopcc build | 7.3 s | 100.1 s |
| `journal-fuzz` (`journal-fuzz-ubsan`, 10,000 cases) | PASS | PASS | 5.9 s | 7.0 s |
| `slopgfx-test-ubsan` | PASS, 80 checks | PASS, 80 checks | 2.5 s | 3.6 s |
| `slopnet-test` | PASS, 157 checks | PASS, 157 checks | 10.8 s | 11.7 s |
| `slopnet-parser-test` unit | 94 checks | 94 checks | 1.8 s | 2.1 s |
| `slopnet-parser-test` fuzz | PASS, 24,000 checks (6,562 rejected, 3,862 bad) | PASS, 24,000 checks (6,566 and 3,836) | 2.4 s | 4.1 s |
| `resolv-test` unit | 115 checks | 115 checks | 1.6 s | 2.1 s |
| `resolv-test` fuzz | PASS, 12,000 checks (4,367 malformed) | PASS, 12,000 checks (4,398 malformed) | 1.7 s | 3.8 s |
| `resolv-host-test` | PASS, 72 checks | PASS, 72 checks | 12.7 s | 13.7 s |
| `slopsh-fuzz` (`slopsh-ubsan`, 12,288 inputs, 90 s budget; added in the review round) | FAIL: budget exceeded at input 4,612 | FAIL: budget exceeded at input 2,619 | 93.2 s | 95.0 s |
| `userdb-fuzz` (`libc-test-ubsan` only, 10,000 files; added) | PASS | PASS | 5.3 s | 8.7 s |
| `config-fuzz` (`libc-test-ubsan` only, 10,000 files; added) | PASS | PASS | 4.9 s | 5.6 s |

All together (the first seventeen rows, before the review round): GCC 223 s, slopcc
1,189 s; `slopcc-components-ubsan-test` (without the six slopnet and resolver rows,
which are 14j's targets) 1,151 s, about 19 minutes, now about 21 minutes with the three
rows added in the review round. Those three ran later, with a load average of 13 to 15
on the host from other containers, which matters for `slopsh-fuzz`'s fixed budget: the
independent reviewer, on an idle container, saw the same suite fail on both builds too
(GCC at input 9,015, slopcc at 6,040), and pass on both with the budget raised (GCC
123 to 135 s, slopcc 181 to 205 s, contended), so slopcc's `slopsh-ubsan` is about 1.5
times slower per input. The GCC targets with all three builds took 32.0 s (`userdb-fuzz`)
and 4.9 s (`config-fuzz`); run on the slopcc build with all three builds,
`config-fuzz` passes (6.5 s) and `userdb-fuzz` fails: the plain debug-allocator
`libc-test-debug` exceeds its 90 s (GCC's: 17 s by the reviewer's measurement), which is
the plain build's matter (14j). `userdb-fuzz`'s limit is 510 s since (`main`, 2026-12-17).

- **No trap of a slopcc-built UBSan program where GCC's has none.** No suite output of
  either build shows a `SIGILL` (or status 132 or -4) outside `ubsan-trap`'s probes,
  and every result is the GCC build's but the two below. So there was nothing to
  reduce or classify, and no undefined behaviour in a component's source showed up.
- **libc-test, compared output.** Run directly under `qemu-x86_64` with the suite's
  controlled environment, each UBSan build's three runs (no argument, one, three) give
  byte-identical standard output and error from both builds, with the same four
  failures of the emulator (`finit_module`, `setrlimit`, `close_range`, `getchar` to
  end of input). Per run: 1.3 s (GCC) and 4.3 s (slopcc) for `libc-test-ubsan`, 15 s and
  57 s for `libc-test-ubsan-debug`, against `libc-test.sh`'s 60 s limit per run (as in
  "libc-test's UBSan build"). CI run 49100100593 on `195c207e` shows it on x86-64: `slopcc-ubsan-libc: PASS`.
- **The two differences are 14j's.** slopsh's three tests with a 1 MiB stack overflow
  it (`SIGSEGV`, not a trap) before the documented nesting limits, as the plain slopcc
  build does (D-149 open question A; the checks make the frames larger still).
  slopcrypto's branch audit gives exactly the plain slopcc build's 32 problems, counts
  included: the instrumentation adds no branch to any audited function (their
  arithmetic is unsigned and their shifts are by constants; D-149 choice 4). The fuzz
  counts differ as in 14j (the tests' unspecified evaluation order, §17; `main` fixed the
  tests since, and both builds count the same).
- **`slopsh-fuzz` is a time budget, not a difference of results:** no input failed on
  either build before the budget ran out, and the reviewer's runs with the budget
  raised pass on both. On x86-64 slopcc's build meets the 90 s: 22 s in CI on 2026-12-20
  (the table above). `userdb-fuzz` with the plain slopcc `libc-test-debug` runs in no
  target (D-150 choice 20).
- **The container's failures** (slopsh's 2, passwd's 2) are the GCC build's too.

**The QEMU suites.** `run-test-libc-ubsan-slopcc`, `run-test-slopinit-ubsan-slopcc`,
`run-test-login-ubsan-slopcc` (with the interactive `run-login-ubsan-slopcc`) and
`run-test-stage6-system-ubsan-slopcc` boot images the GCC build's image scripts make
from the slopcc build's UBSan programs (`build/slop-bin-ubsan/` names them as
`build/bin-ubsan/` names the GCC build's), with deadlines of their own (below). They are the
last four of `make run-tests`, after the slopcc build's seven before them (14i's two and
14j's five; `run-tests-order-test`: 44 suites, the 11 of the slopcc build last;
`run-test-images-test`: 54 images, each made by a prerequisite, and each of the four boots
with the command and the variables of the GCC UBSan suite of the same name without
`-slopcc`). `make -n` of each from an empty `BUILD` lists the slopcc build, the image and
the boot, in that order; the three initramfs images were built here (the stage 6 image needs
`fakeroot`, which the container lacks). CI run 49100100593 on `195c207e` ran them under KVM:
`QEMU boot (libc-test-ubsan, slopcc build)` 1 s; `QEMU boot (slopinit UBSan, slopcc build)`
13 s; `UBSan console login on ttyS0, slopcc build`, whole run 109.31 s; `Stage 6 #9 two-boot
system integration (UBSan binaries, slopcc build)`, boot 1 21.90 s and boot 2 62.06 s.

*Their deadlines (2026-12-20)* follow D-081's rule from their own TCG times, as §17 does for
the plain images: `QEMU_ACCEL=tcg` in the dev container on the D-070 host, one suite at a
time, every deadline raised by its override, one run of each. All four passed. (The stage 6
image was made by the same script as root in a throwaway container with a `fakeroot` that
only runs its command; CI makes it by the normal rule.)

| Suite | What the deadline bounds | GCC's UBSan build | Slowest, TCG | 4 x | slopcc's UBSan build |
|---|---|---|---|---|---|
| `run-test-libc-ubsan-slopcc` | the boot | 60 s | 19 s | 76 | **90 s** |
| `run-test-slopinit-ubsan-slopcc` | the boot | 120 s | 36 s | 144 | **150 s** |
| `run-test-login-ubsan-slopcc` | the whole run | 660 s | 995.9 s | 3,983.6 | **3,990 s** |
| `run-test-stage6-system-ubsan-slopcc` | each boot (boot 2 is the slower) | 270 s | 190.9, **509.3** s | 2,037.3 | **2,040 s** |
| both console suites | a password step | 70 s | 84.2 to 93.2 s | 372.7 | **375 s** |

CI's KVM times above are far shorter and do not govern. The GCC build's suites keep their
deadlines. `make run-test-images-test` names both values of each suite in `TWIN_DEADLINES`
and still compares everything else with the twin. A hang is reported after up to 66.5
minutes in the console login, 34 in a Stage 6 boot and 6.3 in a password step.

### What is open

1. **`return`: closed.** The plan row asked for a case program for "return from a
   value-returning function without a value". The owners decided on 2026-12-19 (question
   331.a): "No check for a missing return value; the plan row is corrected." In C,
   reaching the `}` of a value-returning function is undefined only if the caller uses
   the value (6.9.1p12), which the callee cannot know (D-150).
2. **The suites with slopcc-built components** (the rest of the row; "The UBSan builds
   and suites of the slopcc build"). Done: the UBSan builds of sloplibc, with its thread
   library, and of every C component, built by slopcc's tools alone and compared with
   GCC's; every UBSan host suite of `make check` runs on them, in CI too. Not met:
   slopsh's three small-stack tests, left out by name here and run on the `-O1` build
   since 14l (D-149 open question A, §18). The suites whose fixed time limits fitted GCC's code have
   limits of their own since 2026-12-20 ("The time limits" above).

### Bugs found in earlier sub-items

One, in 14d's lowering (found while writing the bounds cases): an index or pointer
offset of type `__int128` (`a[i]`, `p[i]`, `p + i` with `__int128 i`) failed with
"internal error: malformed IR instruction (ext, ext)", because `N_INDEX` in
`lower_lvalue()` (`lmem.c`) and `scaled_index()` (`lexpr.c`) sign-extended the index
to 64 bits without first taking the low half of a 128-bit value. It blocked the plain
build of the bounds case program, so it was fixed on this branch, test first
(`48ed30f8`: four lines in `tests/slopcc/run/int128.c.in`, which failed before the fix
with that error): the low half is the offset (an offset beyond 64 bits leaves every
object anyway).

## 17. Every other C component built by slopcc's tools (14j)

(§16 is 14k's.) `make slopcc-libc` now builds, besides sloplibc and libc-test (§15),
every other C component and the components' C test programs with `slopcc`, `slopas`,
`sloparc` and `slopld` only, in the same tree `build/slop/`, through the same driver
(`scripts/slopcc-build.py` running `scripts/slopcc-libc.mk`): every recorded command is
one of §15's six fixed forms and the driver's replay reproduces every file. The GCC
build, every existing target and every image are unchanged and stay the default.
Design decision: D-149 (docs/slopcc/DECISIONS.md), with the owners' decisions of
2026-12-19 and the agent's choices that await the owners. **State: implemented** (§7).
**Not built by slopcc's tools:** the four tools themselves and the programs listed under
"What is left out" below; GCC builds those.

### What is built

| Component | Programs and archives in `build/slop/` |
|---|---|
| slophello | `bin/slophello` |
| slopfetch | `bin/slopfetch` |
| sloplibc | `bin/thread-fault` (the thread library's fault test, linked with `--wrap=slop_thread_clone --wrap=free --wrap=read`, as GCC's); the rest of sloplibc is §15's |
| slopcrypto | `lib/libslopcrypto.a`, `bin/slopcrypto-test` |
| slopauth | `lib/libslopauth.a` (checked by `scripts/check-no-test-hooks.sh` with each program that links it) |
| slopuser | `bin/slopuser`, `login`, `login-verify`, `passwd` (each also checked by `scripts/check-no-test-hooks.sh`, outside the restricted build), `getty`, `slopuser-test`, `passwd-test`, `slopuser-auth-test`, `login-tty-survivor` |
| stage 6 tests | `bin/stage6-disk-test`, `stage6-journal-record`, `stage6-crash-writer` |
| slopinit | `bin/slopinit`, `slopctl`, `slopinit-test`, `slopinit-selftest`, `slopinit-test-service`, `logfwd-test` |
| sloplog | `bin/sloplogd`, `sloplog`, `journal-test`, `ratelimit-test`, `journal-fuzz`, `journal-fuzz-debug` (the debug allocator) |
| slopbox | `bin/slopbox`, `slopbox-guard-test`, `slopbox-ps-race-test`, `slopbox-find-race-test` |
| slopgfx | `bin/slopgfx`, `slopgfx-test` |
| slopnet | `bin/slopnet`, `slopnet-parser-test`, `resolv-test` (normal builds of the GCC build's UBSan-only tests, linked with the plain `libsloplibc.a`, D-149 choice 3; since 14k the GCC build's UBSan programs, D-150 choice 15) |
| slopsh | `bin/slopsh`, `slopsh-fault-test` (linked with `--wrap=close --wrap=sh_dup --wrap=setsid --wrap=fork --wrap=flock --wrap=ioctl`, as GCC's) |

38 component programs and 1 archive; with §15's, 40 programs and 3 archives (34 and 36
before `main`'s `slopfetch`, `slopbox-find-race-test`, `thread-fault` and
`login-tty-survivor` came in on 2026-12-19). Each C
file is `slopcc -S` with the GCC rule's `-I`/`-D`/`-U` options, then `slopas` (the
rules in `scripts/slopcc-libc.mk`); each program is `slopld -static -Map=P.map
[--wrap=SYM]... -o P INPUTS` with the GCC link's inputs in its order, passed from the
Makefile as `SLOPB_LINK_<name>`, and the GCC link's wrapped symbols as
`SLOPB_WRAP_<name>` (`slopsh-fault-test` and `thread-fault`; 14i's `slopld` form takes `--wrap=NAME`
between `-Map=` and `-o` since D-145 choice 4 was widened); the ELF audit with the map and, for `slopuser`, `login` and
`passwd`, the test-hook check run afterwards outside the restricted build, on the
verified files (D-149 choice 7). Every real source compiled and linked as it is: no
component source was changed, no slopcc, slopas or slopld refusal was reached, and no
source reaches the constructs of D-145's questions A and B (decided 2026-12-13: long
assembly lines, a 32-bit address register in `__asm__`).

On 2026-12-13 in the dev container, from an empty `build/slop/` (after the merge of 14i
at `a31fba92`): 849 recorded commands (296 `mkdir`, 255 `slopcc -S`, 2 `slopcc -E -P`,
257 `slopas`, 3 `sloparc`, 36 `slopld`), the replay reproduced all 589 files byte for
byte, 43 forbidden names were probed and none was on the build's `PATH` (`mkdir` and
the four tools); 1 min 34 s with the 36 audits and the 3 test-hook checks. After the
merge of 14i at `c71a9d34` (D-145's questions A and B decided and implemented), from an
empty `build/slop/` again: the same 849 commands and 589 files (3 min 8 s), and
`slopcc-libc-compare` gives the same counts: the merge changed no component source and
no rule of the build, and no source reaches the two decided constructs. The same day,
one at a time with `build/test` on a tmpfs: `decisions-check`, `slopas-diff` (626
inputs, 626 objects the same), `slopld-diff` (76 links, 25 runs identical; it builds
every audit stamp, the slopcc build's included), `slopcc-build-check-test` (52),
`slopcc-libc-compare-test` (19), `run-tests-order-test` and `run-test-images-test` (45)
PASS.

After the merge of 14i at `8abbcb82` (the maintainer's review of `c71a9d34`: the driver
hashes only `--source-dirs` and replays from a copy of them in `build/slop.src`; the
comparison checks initial contents over both sides' named objects), `SLOPB_SOURCE_DIRS`
also names the 16 directories the components' recorded commands read (every compiled
source's directory and every `-I` directory, by top directory; D-149 choice 10): with
14i's five alone the replay failed with 135 "No such file or directory". From an empty
`build/slop/`: the same 849 commands, 486 files hashed and copied for the replay, all
589 files reproduced, 43 forbidden names probed and none found (1 min 27 s); every one
of the 596 files of `build/slop/` byte-identical to the build before the merge. One at
a time with `build/test` on a tmpfs: `slopcc-libc-compare` (380 named objects with the
same initial contents and the 9 `FOLDED_GLOBAL` statics counted apart, D-149 choice 8),
`slopcc-libc-compare-test` (30), `slopcc-build-check-test` (56), `slopcc-libc`,
`decisions-check`, `run-test-images-test` PASS.

On 2026-12-19, after the merge of 14i at `b7cd2e63` (the thread library, `slopcc -c` and
about a hundred changes of `main`), `make slopcc-libc` recorded 975 commands (339
`mkdir`, 293 `slopcc -S`, 4 `slopcc -E -P`, 297 `slopas`, 3 `sloparc`, 39 `slopld`),
hashed and copied 552 files for the replay and reproduced all 675 files; 39 programs
audited. No source was refused or changed. `SLOPB_SOURCE_DIRS` gained `slopfetch`. After
the second merge of that day (14i at `fe3d369e`, with `main` at `76f6967a`): 986 commands
(343 `mkdir`, 296 `slopcc -S`, 4 `slopcc -E -P`, 300 `slopas`, 3 `sloparc`, 40 `slopld`),
557 files hashed and copied, 683 reproduced, 40 programs audited. Added: the program
`login-tty-survivor` and its directory `tests/login`, `libc-test-fork.c` in both
libc-tests (through `LIBC_TEST_SRCS`), and slopinit's `supervise.o` and `service.o` in the
link of `logfwd-test`. No component source uses an atomic builtin on a `volatile` object
or assigns to the location counter. The third merge (14i at `e5a650c1`: atomic builtins on
`volatile` objects, the alignment of redeclared objects, slopld's check of the entry
address) left every file of `build/slop/` byte-identical. The fourth (14i at `873de1d0`:
the classes of nested packed members, §14, and `main` at `69735db1`) changed three test
objects, `tests/slopgfx/gfx-test.o`, `tests/slopnet/parser-test.o` and
`tests/sloplibc/resolv-test.o`, and the three programs linked from them, because `main`
changed those sources. The compiler changed nothing: the sources from before the merge, built with
the new slopcc, give every assembly file, object, archive and program byte for byte.

### What is left out

Named by the owners' decision of 2026-12-19 (D-149 choice 15); GCC alone builds these:

| Program or source | What it is | Why it is not built here |
|---|---|---|
| `malloc-debug`; `malloc-test` with its helper `malloc-test-probe` | tests of sloplibc's allocator (`malloc-debug-run`, `malloc-test-run`) | 14i's plan row asks for libc-test, 14j's for the other components and their suites; neither added them |
| `sandbox-probe` | a C helper in the test images of SPAM's build sandbox | its suites test a Rust program; this build has no Rust programs |
| `tests/sloplibc/rust-abi.c`, `tests/rust/native-init.c`, `tests/rust/optional-init.c`, `rust-port/platform.c` | C parts of the Rust tests and of the optional Rust package | the same |
| every UBSan build | | 14k |
| `slopcc`, `slopas`, `slopld`, `sloparc`, their tests and fuzzers | the tools themselves | slopcc compiling itself is 14m |

Building them was not tried, so none is left out because a tool refused it. slopcc compiles
`optional-init.c` (`slopcc-codegen-sources`), but slopld would refuse its
`R_X86_64_DTPOFF64` (§12).

### Tests

| Target | What | In |
|---|---|---|
| `slopcc-libc` | §15's build and check, now of every component | `make check` |
| `slopcc-libc-compare` | §15's comparison, now of all 300 objects, 3 archives and 38 programs (36 of them components'; the parser and resolver tests: objects only, against GCC's UBSan objects); GCC `-O2` effects allowed only by name, object by object, and `FOLDED_GLOBAL`'s statics, only in slopcc's object, left out of the initial-contents check and counted apart (D-149 choice 8) | `make check` |
| `slopcc-build-check-test` | §15's builds, 56 now (14i's, its `--wrap` cases among them, and 4 for 14j's paths: a GCC object linked into a program; a link naming a GCC-made archive; a GCC archive copied over `lib/libbc.a`; a GCC-linked program copied into `bin/`, each failing with its message) | `make check` |
| `slopcc-libc-compare-test` | §15's comparison negatives, 37 now: a test program copied into `bin/` ("no GCC-built link map"); one per named GCC `-O2` list (`o2-call`, `o2-dropped`, `o2-folded`, `o2-moved`, `o2-removed`, from `tests/slopcc-build/libccompare/o2.c.in`): the same effect outside its list must fail; and 8 for `FOLDED_GLOBAL` (the fixture compiled as `slopuser/main.o` where needed): a listed static passes and is counted apart (`folded-listed`), while an unlisted one only on GCC's side, a listed name in another object, of another section kind or size, on both sides, on GCC's side only or missing must fail | `make check` |
| `slopcc-components-test` | every host suite below, in `build/slop-run/`, `slopsh-test-slopcc` alone after the others; one `suite-time:` line per suite with its run time and result | the CI job of the same name (D-149 choice 1) |
| `run-test-slopcc`, `run-test-slopinit-slopcc`, `run-test-login-slopcc`, `run-test-slopnet-slopcc`, `run-test-stage6-system-slopcc` | the GCC suites' QEMU boots of images made by the same image scripts from `build/slop/bin` (`build/slopcc-initramfs.cpio`, `slopcc-slopinit-`, `slopcc-login-`, `slopcc-slopnet-initramfs.cpio`, `slopcc-stage6-root.img`), with the same deadlines (D-149 choice 5), after every default-build suite (choice 11) | `make run-tests` |
| `run-login-slopcc` | interactive boot of the login image (choice 14) | by hand |
| `slopcc-libc-repro` | 14i's two clean builds of the slopcc build compared byte for byte (`scripts/tests/slopcc-repro-test.sh`), now also `libslopcrypto.a`, every program of `slop/bin` (at least 38 besides libc-test) and the five images above; needs `fakeroot` for the stage 6 image; `repro-check` is the default build's only (choice 13) | `make check`, last |
| `run-test-images-test` | every `run-*` rule's `INITRAMFS="$(VAR)"` or `IMAGE="$(VAR)"` is non-empty and made by one of its prerequisites (from make's database, `make -pq`; boots nothing); also no make warning while reading the makefiles and no `.audit-*` stamp with `%`; and every slopcc QEMU suite boots with the same command and variables as its default twin, but for the image, the label, the console tests' interactive target and the deadlines that its table `TWIN_DEADLINES` gives for both | `make check` |
| `run-tests-order-test` | no slopcc QEMU suite runs before the last default-build suite of `run-tests` (all seven, 14i's two libc-test boots included) | `make check` |

The host suites, one target each (`make slopcc-components-test` runs them all):
`slophello-test-slopcc`, `slopfetch-test-slopcc`, `thread-fault-test-slopcc`,
`slopbox-test-slopcc`, `slopsh-test-slopcc`, `sloplog-test-slopcc`, `slopinit-test-slopcc`, `logfwd-test-slopcc`,
`journal-fuzz-slopcc`, `slopcrypto-test-slopcc`, `slopuser-test-slopcc`,
`slopuser-auth-test-slopcc`, `passwd-test-slopcc`, `slopnet-test-slopcc`,
`slopnet-unit-slopcc`, `slopnet-fuzz-slopcc`, `resolv-unit-slopcc`,
`resolv-fuzz-slopcc`, `resolv-host-test-slopcc`, `slopgfx-test-slopcc`. Each runs
`slopcc-build.py verify`, then the suite unchanged with `BUILD=build/slop-run`, whose
`bin/`, `lib/` and `obj/` are links into `build/slop/`, so the suites' reports and
scratch files stay out of the verified tree (D-149 choice 12). Four suites take
environment variables whose default is the old behaviour (`SLOPSH_SPAM` and
`SLOPSH_LEFT_OUT`, `JOURNAL_FUZZ_BINS`, `SLOPCRYPTO_TEST_BINS`,
`SLOPCRYPTO_TEST_ARCHIVES` and `SLOPCRYPTO_BRANCH_LIST`, `SLOPUSER_AUTH_TEST_BUILDS`;
D-149 choices 1, 2 and 4), and six take their time limits that way ("Time limits" below).

**Left out of `slopsh-test-slopcc`** (owners' decisions of 2026-12-19, D-149 choice 1 and
open question A): `test_deep_recursion_through_nested_bodies`,
`test_eval_and_dot_nesting_with_a_small_stack` and
`test_nesting_limits_with_a_small_stack`, which run the shell with a 1 MiB stack; since 14l
they run on the `-O1` build (`slopcc-slopsh-opt-test`, §18). The list is `SLOPSH_SLOPCC_LEFT_OUT` in `slopcc-build/rules.mk`;
the suite prints each as `LEFT OUT`, and a name that is no test fails it, as do any other
test, any other build (the GCC build, its UBSan suites and the `-O1` slopcc build) or a
selection that leaves no test to run (`make slopsh-left-out-test`, in `make check`, #393).

**slopcrypto's branch list for slopcc** (owners' decision of 2026-12-19, D-149 choice 4):
`slopcrypto-test-slopcc` checks slopcc's objects against
`scripts/tests/slopcrypto-branches-slopcc.txt`: for 61 functions, each conditional jump's
instruction and the condition it tests (84 jumps), reviewed one by one. A jump more or
less, another instruction, a function that is gone or an unlisted callee fails. The list
is a review of the jumps in today's output only. slopcc makes no promise about the timing
of its code, timing was not measured, and the check does not see a condition that changes
while the instruction stays the same. The table of causes under "Results" is from
2026-12-13, before the list.

### Results (2026-12-19)

After the merge of 14i at `b7cd2e63` and the owners' decisions, dev container:

- `slopcc-libc-compare` PASS: 297 objects equal to GNU `as`'s; against GCC's objects the
  same 1,274 global symbols defined and 5,270 undefined, 59 global objects, 445 named
  objects with the same initial contents and 9 more by `FOLDED_GLOBAL`, 316 block-scope
  statics; 3 archives with the same 164 members; 37 programs linking the same 1,001
  members and defining the same 8,647 global symbols. Six new named entries: calls only
  GCC makes in five objects (`GCC_CALLS`, 11 now with 14i's one and the five of slopsh)
  and one folded static (`FOLDED`, 7 now), D-149 choice 8.
- `slopcrypto-test-slopcc` PASS with the branch list (95 s). The check fails on each of:
  another instruction, another count, an unlisted callee, a stale entry, a callee no
  longer allowed, a malformed row, a missing file, and a mutant of `ec_scalarmult` that
  branches on the scalar's bit ("has 2 conditional branch(es), expected 1").
- `slopsh-test-slopcc`: 180 tests run, 3 left out by name; the same 6 tests fail as in the
  container with GCC's build (below). `slopfetch-test` stops in the container with both
  builds (two directory names that differ only in case); on a tmpfs the slopcc build
  passes its 47 checks. `thread-fault-test-slopcc` and `slopgfx-test-slopcc` (170 checks)
  PASS. The other suites were not run again here; the CI job runs them all.
- **The first run of the CI job** `make slopcc-components-test` (run 50546714513 on
  `8f140d5e`) passed: every suite, `slopsh-test` with 180 tests (three left out),
  `slopfetch-test` and `passwd-test` without the container's failures. The job took 8 min
  24 s, the target 6 min 37 s, of which `passwd-test` about 5 min beside the other
  suites and `slopsh-test` alone about 30 s. `make run-tests` passed in the same run.

After the second merge (14i at `fe3d369e`): `slopcc-libc-compare` PASS with no new entry
(300 objects, 1,282 global symbols defined and 5,415 undefined, 458 named objects and the
9, 332 block-scope statics, 38 programs with the same 1,028 members and 8,894 global
symbols); `slopcrypto-test-slopcc` PASS with the branch list unchanged;
`logfwd-test-slopcc` (10 checks), `slopinit-test-slopcc` and `slophello-test-slopcc` PASS.

After the third merge (14i at `e5a650c1`): `slopcc-libc-compare` PASS with no new entry,
`slopcc-libc-compare-test` (37), `slopcc-build-check-test` (56), `slopcc-sema` and
`slopcc-codegen-sources` (393 runs each), `slopcc-diff` (393 runs), `slopld-diff` and
`slopas-diff` PASS.

**The second run of the CI job failed on time limits** (run 50548455216 on `2dc31161`,
17 min 43 s, 15 min 19 s for the target): four suites, each on a fixed limit that guards
against a hang; every other suite passed. The slow step of each, measured without a limit
in the dev container, alone and with all four at once on 4 CPUs, and what the two CI runs
show:

| Step (its limit) | GCC alone | slopcc alone | slopcc, four at once | CI run 1, passed | CI run 2, failed |
|---|---|---|---|---|---|
| `journal-fuzz-debug`, whole run (90 s) | 6.3 s | 36.6 s | 64 to 84 s | 38 s | stopped at 90 s |
| `slopcrypto-test`, whole run (120 s) | 1.7 s | 82.7 s | 84 to 91 s | at most 63 s | stopped at 120 s |
| `slopuser passwd` with the lock held: one password hash and a 1 s wait (15 s) | 1.4 s | 12.4 s | 13.3 s | passed | stopped at 15 s |
| `passwd` until the test build stops itself under the lock: two password hashes (400 polls, 20 s and a little more) | 0.7 s | 22.8 s | 23.4 to 23.8 s | passed | still computing (state R), twice |
| one check of a password, from `passwd-test`'s log, nothing else running | | 11.6 s | | 4.7 s | 13.6 s |

Nothing hangs and no result is wrong: every step ends with the expected status, and
`passwd` takes the lock, has written nothing before it, and stores the hash that Python's
PBKDF2 computes for the new password. `slopcrypto-test` and `journal-fuzz-debug` are the
same files, byte for byte, in both runs, and AES-128-GCM of 1 MiB took 1.46 s in the
first and 4.32 s in the second: the runner is about 3 times slower for this code. Running
the suites one after another would not be enough: `passwd-test` failed near its end, with
no other suite running. With the limits ten times as long (a trial, not committed) all
four suites finished here: three PASS, and `passwd-test` with only the container's 3
failures. So the job could fail on a slow runner; since 2026-12-20 the slopcc build has
limits of its own ("Time limits" below).

The third run (50553592922 on `635fa26d`) passed in 8 min 22 s, on a runner like the first
one's. Its `suite-time:` lines, side by side: `passwd-test` 315 s, `slopuser-auth-test`
90 s, `slopcrypto-test` 58 s, `slopuser-test` 53 s, `journal-fuzz` 43 s, `slopsh-test` 28 s,
`sloplog-test` 15 s, `resolv-host-test` and `slopgfx-test` 11 s each, `slopnet-test` 8 s, the
other ten 0 to 1 s. `make run-tests` passed too, and `slopcc-sema`,
`slopcc-codegen-sources` and `slopcc-libc-math` (65 checks) in both `make check` jobs, which
failed in `slopcc-libc-test` alone (§15): in one, all four long runs of `slopcc-debug` were
stopped at 60 s; in the other three passed and the one under `ulimit -v` was stopped. In QEMU
with KVM the same program, alone, needed 14 s of its 60 s (slopcc's default build: 3 s).
Four `make check` jobs of that night (two on 14i's `e5a650c1`, two here) give the whole suite
`slopcc-libc-test` 165, 220, 230 and 267 s, with one run stopped in the first three and four
in the last: so one long run of `slopcc-debug` takes roughly 25 to 50 s on three of the
runners and more than 60 s on the fourth, side by side with other suites. How long the
run under `ulimit -v` takes on a runner is not known: it was stopped every time.

After the fourth merge (14i at `873de1d0`), PASS in the dev container: `slopcc-libc` (986
commands, 683 files replayed), `slopcc-libc-compare` (every count as after the second merge,
no new entry), `slopcc-libc-compare-test` (37), `slopcc-build-check-test` (56), `slopcc-sema`
and `slopcc-codegen-sources` (393 runs each), `slopcc-abi-matrix` (1,595 signatures),
`slopcc-test` (422), `slopcc-parse-test` (450), `slopcc-sema-test` (852),
`slopcc-codegen-test` (683), `slopld-test` (848, 3 skipped), `slopcc-diff` (393),
`slopld-diff` (79 links), `slopas-diff`, `slopuser-auth-test` on both builds (one check
skipped: the mount does not enforce file modes) and twelve quick component suites.

**The fourth run of the CI job failed as the second did** (run 50563283125 on `f0bea241`,
18 min): `journal-fuzz-debug` stopped at 90 s, `slopcrypto-test` at 120 s, the `slopuser
passwd` step at 15 s, and `passwd` was twice still computing under the lock (state R).
Every other suite passed. The `suite-time:` lines, against the third run's: `passwd-test`
787 s (315), `slopuser-auth-test` 208 s (90), `slopcrypto-test` 121 s (58), `slopuser-test`
110 s (53), `journal-fuzz` 100 s (43), `sloplog-test` 34 s (15), `slopgfx-test` 32 s (11),
`slopsh-test` 31 s (28), `resolv-host-test` 11 s (11), `slopnet-test` 8 s (8), the other ten
0 to 3 s. In each of the four that failed a step was stopped at its limit, so their
times are not full run times. `make run-tests` passed; `slopinit`'s boot, which now fails on an unmount error
too, took 17 s of its 120 s. Both `make check` jobs failed in `slopcc-libc-test` alone, with
`slopcc-debug limited` stopped at 60 s.

The fifth merge (14i at `281ae914`) changed nothing outside `docs/`. The fifth run of the job
(50567239670 on `43b5290e`) passed in 8 min 33 s, `passwd-test` in 313 s.

**Time limits (2026-12-20).** D-081's rule, applied per build as D-191 does, answers
D-149's question C: a limit is 4 times the slowest time measured on the slowest supported
host, rounded up to 30 s for a whole run (at least 60 s) and to 5 s for password steps.
Measured in the test VM of D-070 (`qemu-system-x86_64` with TCG, 2 CPUs, 1 GB), the steps
of the first four suites alone, three times, and those of `sloplog-test` and `slopsh-test`
in four runs of the whole suite (two tests of the first `slopsh-test` run failed in the
timing wrapper, not in the shell); every step ended with the expected result:

| Limit | What it bounds | GCC's builds | Slowest of the runs in the VM | 4 x | slopcc's build |
|---|---|---|---|---|---|
| `JOURNAL_FUZZ_TIMEOUT` | each run of `journal-fuzz-debug` and `journal-fuzz` | 90 s | 138.6, 139.4, **142.6** s (`journal-fuzz`: 1.2 s) | 570.4 | **600 s** |
| `SLOPCRYPTO_TEST_TIMEOUT` | one run of `slopcrypto-test` | 120 s | **296.9**, 290.0, 286.4 s | 1,187.5 | **1,200 s** |
| `SLOPUSER_TEST_STEP_LIMIT` | `slopuser passwd` with the lock held: one hash and a 1 s wait | 15 s | **81.6**, 60.8, 58.3 s | 326.4 | **330 s** |
| `PASSWD_TEST_STEP_LIMIT` | the steps of `passwd` with one hash: root's change with the lock held (81.7, 58.2, 58.1 s), behind a stopped `passwd` (58.6, 57.0, 57.0 s) and with the lock free (81.5, 57.1, 56.9 s); the check of the old password (80.8, 55.7, 57.0 s) | 15 s | **81.7** s | 326.8 | **330 s** |
| `PASSWD_TEST_STOP_LIMIT` | `passwd` until it stops itself under the lock: two hashes | 20 s | **125.8**, 112.8, 115.4 s | 503.1 | **505 s** |
| `SLOPLOG_TEST_POLL_LIMIT` | a poll of `sloplog-test` for a record or the daemon's start | 10 s | 3.64, 3.62, 3.70, **4.00** s | 15.98 | **20 s** |
| `SLOPLOG_TEST_QUERY_LIMIT` | one run of `sloplog` in `sloplog-test` | 5 s | **1.32**, 1.29, 1.26, 1.28 s | 5.27 | **10 s** |
| `SLOPSH_TEST_RUN_LIMIT` | one run of the shell in `slopsh-test` (the slowest expands `many/*`) | 5 s | 3.61, 3.69, 3.72, **3.73** s | 14.91 | **15 s** |

The host ran another container during the first round of password steps, the slowest one;
by the rule it counts. The lock's holder in `slopuser-test` and
`passwd-test` keeps the lock for at most 4 times the step limit (60 s by default, as
before), so that it outlives the steps that wait for it. The limits of GCC's builds are
unchanged, and `NAME=N` overrides a limit in both builds. CI's runs do not set the limits;
on its slow runner these steps needed more than 90, 120 and 15 s, and one password check
13.6 s.

The first four suites are the ones that failed on CI. The last two never did, but their
steps break the rule there (GCC's build of the same two suites does not). Every other
limited step of the slopcc build's host suites was timed in the same VM and keeps its
limit:

| Suite | Slowest limited step | 4 x | Limit |
|---|---|---|---|
| `slopnet-fuzz-slopcc`, `resolv-fuzz-slopcc` (whole run) | 10.1 s, 10.2 s | 41 | 600 s |
| `thread-fault-test-slopcc` (whole run) | 0.2 s | 0.8 | 10 s |
| `slopfetch-test-slopcc` | 0.13 s | 0.5 | 20 s |
| `logfwd-test-slopcc` | 0.34 s; 0.13 s | 1.3; 0.5 | 10 s; 5 s |
| `slopnet-test-slopcc` | 1.0 s | 4.1 | 20 s |
| `resolv-host-test-slopcc` | 4.0 s | 16.2 | 30 s |
| `slopsh-test-slopcc`, terminal | 1.05 s | 4.2 | 5 s |
| `sloplog-test-slopcc`, `sloplog -f`; a socket; 1,000 records | 2.4 s; 2.7 s; 1.1 s | 9.8; 10.9; 4.5 | 20 s (was 10 s); 30 s; 30 s |

The other suites have no limit of their own.

**The QEMU suites' deadlines (2026-12-20).** The same rule, measured as D-081 says: QEMU
with TCG (`QEMU_ACCEL=tcg`) in the dev container on the D-070 host, one suite at a time,
every deadline raised so that nothing is cut short, one run of each suite and a second of
`run-test-slopnet-slopcc` and `run-test-stage6-system-slopcc`. All passed. An image of the
slopcc build keeps the default twin's deadline where 4 times its slowest time fits in it:

| Suite | What the deadline bounds | GCC's build | Slowest, TCG | 4 x | slopcc's build |
|---|---|---|---|---|---|
| `run-test-slopcc` | the boot | 60 s | 6 s | 24 | 60 s |
| `run-test-slopnet-slopcc` | the boot | 60 s | 14, 14 s | 56 | 60 s |
| `run-test-libc-slopcc` | the boot | 60 s | 19 s | 76 | **90 s** |
| `run-test-slopinit-slopcc` | the boot | 120 s | 34 s | 136 | **150 s** |
| `run-test-libc-slopcc-debug` | the boot | 60 s (`run-test-libc`) | 214 s | 856 | **870 s** |
| `run-test-login-slopcc` | the whole run | 360 s | 868.74 s | 3,475 | **3,480 s** |
| `run-test-stage6-system-slopcc` | each boot (boot 2 is the slower) | 180 s | **492.35**, 469.37 s | 1,969.4 | **1,980 s** |
| both console suites | a password step | 25 s | 88.55, **89.58** s | 358.3 | **360 s** |

The password steps took 76.0 to 77.7 s in the console login, 76.8 to 89.6 s in the two
Stage 6 runs (the slowest is `slopuser passwd`), 78.7 and 79.7 s for a refused login; as
for GCC's and the UBSan images, one value covers every step of both suites. Another
agent's container ran on the host meanwhile, which by the rule counts too. Stage 6 boot 1
took 179.64 and 183.37 s. On CI's KVM (run 50582731238) the same steps took 11 to 17 s, the
console login 152 s, boot 2 76 s and the debug libc-test 34 s: up to 70 % of the old
deadlines. The dev image has no `fakeroot`, so for the measurement the Stage 6 image was
made by the same script as root in a throwaway container; CI makes it by the normal rule.
The `*-slopcc` rules pass the values, `TIMEOUT=N`, `LOGIN_TIMEOUT=N` and
`FAILED_LOGIN_TIMEOUT=N` still override them, and the default build's suites keep theirs.
`make run-test-images-test` pins both sides in one table, `TWIN_DEADLINES`.

`make component-limits-test` (in `make check`) pins the limits of both builds' host suites.

**What a hang costs now:** the job reports a hung `journal-fuzz-debug` after 10 minutes
instead of 1.5, a hung `slopcrypto-test` after 20 instead of 2, a hung password step after
5.5 minutes instead of 15 s, and a `passwd` that never stops under the lock after 8.4
minutes instead of 20 s. The suites run side by side, so any one of these still ends as
that suite's failure well before the 120 minutes of a CI job. A QEMU suite that hangs is
reported after up to 58 minutes (the console login; 6 for one password step), 33 (a Stage
6 boot), 14.5 (the debug libc-test) instead of 6, 3 and 1. `make run-tests` takes about 7
minutes on CI, so one such hang still ends as that suite's failure inside the job's 120
minutes; hangs in several of these suites at once may not. The steps of the host suites
that never had a limit still have none: a hang there ends with the job. 14l's optimised
build needs new measurements, and then shorter limits.

### Results (2026-12-13)

Run locally in the dev container (x86-64 under Rosetta on an arm64 Mac), one suite at
a time, each on the GCC build and on the slopcc build, after the move to 14i's driver
and the merge of 14i at `0f36abe8`; wall times from the same machine. The GCC side ran
the suites' scripts directly; the slopcc side ran the `*-slopcc` targets, which add
about 2 to 3.5 s of make and `verify` (the 0.03 s unit tests take 1.8 to 3.7 s there).
`slopcc-build.py verify build/slop` passed after every suite. The "earlier" column is
the first version of 14j (before the merge and the copy change of D-144 choice 15,
scripts run directly). A result that differs between the two builds is a finding; a
failure both builds share is the container's.

| Suite | GCC build | slopcc build | GCC | slopcc | slopcc earlier |
|---|---|---|---|---|---|
| `slophello-test` | does not start under Rosetta (bss-only segment, known, §12) | PASS | 0.6 s | 2.0 s | — |
| `slopbox-test` | PASS, 223 checks | PASS, 223 checks | 4.9 s | 10.4 s | 6.6 s |
| `slopsh-test` (183 tests) | 6 tests fail | 9 tests fail (failures=13 with subtests: the same 6 and the 3 small-stack tests); the 5 tests of `slopsh-fault-test` pass | 41.9 s | 50.1 s | 82.2 s |
| `sloplog-test` | PASS, 56 checks | PASS, 56 checks | 2.7 s | 11.5 s | 15.6 s |
| `slopinit-test` | PASS | PASS | 0.9 s | 5.4 s | 1.4 s |
| `logfwd-test` | PASS, 4 checks | PASS, 4 checks | 0.6 s | 4.0 s | 0.7 s |
| `journal-fuzz` (10,000 cases) | PASS (debug 5 s, normal 2 s) | PASS (debug 38 s of its 90 s, normal 2 s; the same 1,424 records) | 17.0 s | 50.2 s | 108.6 s, FAIL (debug 175 s) |
| `slopcrypto-test` | PASS | vectors PASS; constant-time branch audit FAIL (32 problems) | 4.2 s | 86.8 s | 88.7 s |
| `slopuser-test` | PASS | PASS | 14.7 s | 71.6 s | 72.6 s |
| `slopuser-auth-test` | PASS | PASS | 6.2 s | 150.1 s | 146.6 s |
| `passwd-test` | 3 failures | the same 3 failures | 26.9 s | 480.6 s | 469.6 s |
| `slopnet-test` | PASS, 157 checks | PASS, 157 checks | 9.4 s | 13.3 s | 9.3 s |
| `slopnet-parser-test` unit | 94 checks | 94 checks | 0.05 s | 3.7 s | 0.03 s |
| `slopnet-parser-test` fuzz | PASS, 24,000 checks (netlink 6,562 rejected, DHCP 3,862 bad) | PASS, 24,000 checks (6,566 and 3,836) | 0.3 s | 5.2 s | 1.6 s |
| `resolv-test` unit | 115 checks | 115 checks | 0.03 s | 3.4 s | 0.03 s |
| `resolv-test` fuzz | PASS, 12,000 checks (4,367 malformed) | PASS, 12,000 checks (4,398 malformed) | 0.2 s | 5.2 s | 1.8 s |
| `resolv-host-test` | PASS, 72 checks | PASS, 72 checks | 11.6 s | 15.4 s | 11.4 s |
| `slopgfx-test` | PASS, 80 checks | PASS, 80 checks | 1.0 s | 4.7 s | 1.1 s |

All together: GCC about 141 s, slopcc about 969 s (16 min).

- **The failures both builds share are the container's:** `slopsh-test`'s 6 (an
  unreadable file in `.`, editor completion, a glob case, pipeline setup failure, a
  sourced script's descriptor, `test_files`) with the same messages in both builds
  (one differs only in the size of the shell binary the test reads back), and
  `passwd-test`'s 3 (an unreadable shadow file accepted, closed descriptors 2 and 12),
  the same in both. `sloplog-test` cannot bind its Unix socket on the container's bind
  mount for either build (`EINVAL`); both ran with their run directory on a `tmpfs`.
  CI (x86-64) must pass them completely.
- **The three known failures, against the first version:** slopsh's three small-stack
  tests unchanged (open question A); slopcrypto's branch audit unchanged (32 problems,
  choice 4); `journal-fuzz-debug` now passes (choice 6). The five slopsh tests that run
  `slopsh-fault-test` errored while the slopcc build could not link it (the program
  was missing); with 14i's `--wrap` form it is built and they pass (the `slopsh-test`
  row: the run after the merge of `a31fba92`; the other rows are from the run before
  it, which changed no other program).
- **slopsh, 3 tests with a 1 MiB stack** (`test_deep_recursion_through_nested_bodies`,
  `test_eval_and_dot_nesting_with_a_small_stack`,
  `test_nesting_limits_with_a_small_stack`): the slopcc-built shell overflows the stack
  (`SIGSEGV`) before it reaches its documented nesting limits, because every value has
  a frame slot of its own (`sh_p_compound` 1,200 bytes against GCC `-O2`'s 104 and
  `-O0`'s 64). GCC `-O0` passes all three at 1 MiB (it needs 68 to 944 KiB per case);
  the slopcc build's failing cases need 1,440 to 6,656 KiB, linear in the depth, and the
  `eval` case 6,656 KiB (6.5 MiB), 81% of Linux's 8 MiB default (D-149 open question
  A). Not a miscompilation.
- **The parser and resolver fuzz tests run different inputs in the two builds.** Their
  generators call `next_random()` twice in one expression
  (`tests/slopnet/parser-test.c` line 619, `tests/sloplibc/resolv-test.c` line 478),
  whose evaluation order C leaves unspecified; GCC and slopcc pick different orders,
  so the inputs and the rejected counts differ while both builds pass every check.
  This was a defect of the tests on `main`, fixed there since (merged 2026-12-20): both
  builds now report 6,562 netlink and 3,862 DHCP inputs rejected and 4,367 DNS replies
  malformed.
  What was verified instead: the reviewer of PR #217 built copies with the order fixed
  with each tool chain, and they agree at 12,000, 400,000 and 1,000,000 inputs per
  parser and DNS replies.
- **slopcrypto's constant-time branch audit** checks branch and call counts against a
  table of GCC `-O2` counts (D-149 choice 4). Where slopcc's extra jumps come from,
  checked against the sources by the reviewer of PR #217:

  | Functions | slopcc's jumps (GCC table) | What they test |
  |---|---|---|
  | `fe25519_mul` | 12 (0) | 6 × the 128-bit shift `>> 51` (count 0? count < 64?) |
  | `bn_add`, `bn_sub`, `bn_less_than` | 3 each (2) | loop, 128-bit shift `>> 64` |
  | `bn_mont_mul` | 15 (10) | 5 loops, 5 × shift `>> 64` |
  | `fe25519_add`/`_sub`, `slop_aes128_encrypt`, `ec_scalarmult`, `bn_*` loops; the unlisted callees `add_round_key`, `mix_columns`, `load_le64`, `store_le64` | loop counts | public loop indices (not inlined, not unrolled) |
  | `check_private_key`, `slop_p256_public_key`, `slop_p256_ecdh`, `bn_from_bytes`, `bn_to_bytes` | `?:` and tests | NULL arguments, key valid or not, decode results, public lengths |
  | `fe25519_cmov`, `cswap`, the AES S-box functions, `ec_point_add`/`_double`/`_select`, field arithmetic | 0 | none |

  No jump tests a secret. All 128-bit shifts in slopcrypto (`bignum.c`, `fe25519.c`)
  are by a constant, checked by the agent; a 128-bit shift by a secret count would
  branch on the secret in slopcc's code (the known limit). This does not make the
  slopcc-built crypto constant time, and nothing here says it is. Throughput of the
  slopcc build: AES-128-GCM 0.3 MB/s, ChaCha20-Poly1305 4.8 MB/s (GCC: 5.1 and
  154.3).
- **Speed.** The account suites spend their time in PBKDF2 (the old password check
  takes 10,660 ms against 426 ms) and did not change with the copy change; the slopcc
  code has no optimisation yet (14l).
- **Cost.** The host suites on the slopcc build take about 969 s here, beyond the
  limit of about 10 minutes for `make check`: they are the separate target
  `slopcc-components-test` (D-149 choice 1, with the alternatives).
- **Comparison** (`slopcc-libc-compare` PASS): 257 objects, every one equal to GNU
  `as`'s from the same assembly; against GCC's objects the same 1,105 global symbols
  defined, 4,393 undefined, 44 global objects of the same sizes, 380 named objects with
  the same initial contents over both sides' names (since the merge of 14i at
  `8abbcb82`; 208 before, when only slopcc's names with GCC's counterparts were
  compared) and the 9 `FOLDED_GLOBAL` statics only in slopcc's object counted apart,
  282 block-scope statics of the same sizes; 3 archives with GCC's
  142 members and 901 index entries; 34 programs linking the same 762 archive members
  and defining the same 6,272 global symbols (`slopsh-fault-test`'s `__wrap_` and
  `__real_` symbols included). Explained differences: 6 constant statics
  GCC folded away, 9 GCC switch tables, 114 GCC clones, 1,498 local functions GCC
  inlined away, 317 unused static functions, and the named GCC `-O2` effects of D-149
  choice 8 (`memset` calls 5, file-scope statics 9, moved 1, removed 1, references
  only from removed functions 25; the 2 UBSan-only objects). Relocations:
  `R_X86_64_64` 53,584, `R_X86_64_PC32` 18,492, `R_X86_64_PLT32` 16,088.
- **CI on `96bae894`** (run 49096622584, before the merge of 14i at `8abbcb82`): all
  three jobs passed. `make check` printed `slopas-diff: PASS`, `libc-test: PASS (slopcc,
  slopcc-debug)`, `slopcc-libc-compare: PASS`, `slopcc-libc-repro: PASS` (the
  components' programs and images included) and `run-test-images-test: PASS (45 run-*
  images, each made by a prerequisite; no make warning, no audit stamp with %)`; `make
  run-tests` passed with the seven slopcc QEMU suites (`run-test-libc-slopcc`, `-debug`
  and the five of 14j, the login suite in 129 s of its 360). The maintainer approved PR
  #217 at that head ("merge after its base, #212").
- **The QEMU suites** were not booted locally. CI run 49063165771 on `62e4bd6c` (the
  first version, before the move to 14i's driver) ran them for the first time in `make
  run-tests`, which passed: `run-test-slopcc` PASS, `run-test-slopinit-slopcc` PASS
  (13 s of 120 s), `run-test-login-slopcc` PASS (47 checks), `run-test-slopnet-slopcc`
  PASS, `run-test-stage6-system-slopcc` its checks passing; 36 slopcc programs audited;
  14i's slopcc debug libc-test booted in 28 s of 60 s. The same run's `make check
  (root)` failed only on `slopas-diff` (D-145 A and B, decided since; `slopas-diff`
  passes after the merge of 14i at `c71a9d34`); `run-test-images-test` passed before it
  (45 rules) and nothing after `slopas-diff` ran. `make -n` of each of the
  five suites from an empty build directory (2026-12-13, after the move) shows
  `slopcc-build.py build`, the `verify` steps, the three test-hook checks, the audits,
  then the image recipe (`make-initramfs.sh`, or `make-stage6-root-image.sh`) and the
  boot.
- **A defect CI found earlier (run 49061844335 at `c56c77ec`).** `run-test-slopcc`
  booted without building its image: the image variables were defined with `:=` below
  the `run-*` rules that list them as prerequisites, and make expands prerequisites
  when it reads a rule. Fixed (`fb3f2a25`); `run-test-images-test` catches it. The same
  run showed that the slopcc suites, placed early in `run-tests`, stopped every later
  GCC suite; they now run last (D-149 choice 11, `run-tests-order-test`). Since the
  merge of 14i at `a31fba92` all seven slopcc QEMU suites run after the default build's
  last (`run-test-stage6-system-ubsan`): `run-test-libc-slopcc`, `-debug`, then the
  five of 14j; `make -n run-tests` from an empty build directory shows the boots in
  that order.

### Bugs found in 14d to 14h

None. No miscompilation, assembler or linker difference was found in the components:
every difference between the two builds above is explained by the missing optimiser
(14l), the frame-slot allocation, the 128-bit shift expansion or the tests' unspecified
evaluation order. The reviewer's differential runs (20,800 slopbox cases, 3,400 slopsh
scripts, 1,808 slopcrypto API iterations) found no output difference.

### Not done in 14j

- The three left-out slopsh tests (D-149 open question A): 14l runs them on its `-O1`
  build (§18).
- `slopcc-libc-repro` with the components and the QEMU suites do not run locally
  (`fakeroot` for the stage 6 image is absent from the dev container); CI runs both.
- The programs under "What is left out", the UBSan builds (since 14k in the
  same build, §16) and the Rust programs (SPAM, out of 14's scope).

## 18. Basic optimisation and the measured gain (14l)

**State (2026-12-20):** done on its branch (`stage8-14l-slopcc-opt`, stacked on 14k,
which merges 14i and 14j; D-151), both thresholds of criterion 12.6 met, with the thread
features of 14d to 14k since 2026-12-20. The agent's
choices of D-151 await the owners.

The owners' fixed list (§1 item 8): constant folding and propagation, dead-code
elimination and register allocation, each with tests, plus the measured gain. Nothing
else (no inlining, no loop transformations, no vectorisation).

### Options

| Option | slopcc |
|---|---|
| none, or `-O0` | no optimisation (the default; every build and suite before 14l is unchanged, byte for byte) |
| `-O1`, `-O` | the three transformations; the last `-O` option counts |
| `-O2`, `-O3`, `-Os`, `-Oz`, `-Ofast`, `-Og`, `-O01`, `-O1x`, ... | usage error, status 2: `slopcc: optimisation level not supported: slopcc has -O0 (the default) and -O1 (or -O; docs/slopcc/README.md §18)` |
| `--opt-passes=LIST` | with `-O1` only: run the listed transformations (`fold`, `dce`, `regalloc`, comma-separated, each at most once); without `-O1`, or with another name, a usage error |

The options act on `-S`, `-c` and `--dump-ir`; `-E`, `-fsyntax-only` and the dumps of the
tree and types accept and ignore them.

### The transformations

`opt_function()` (`slopcc/opt.c`) runs on each checked IR function, after 14k's checks
are in it: promotion, folding, coalescing, dead-code elimination (folding and
elimination once more when a branch was folded), allocation. `ir_check()` runs after
them: a pass that broke the IR is an internal error, never wrong code.

- **Constant folding and propagation** (`slopcc/ofold.c`). A vreg with one
  definition, an `IR_CONST`, is a constant wherever it is read; an instruction whose
  operands are all constants becomes an `IR_CONST` of its result, computed as the
  processor computes it (two's complement in 32 or 64 bits), a branch on constants a
  jump; repeated until nothing changes, so constants flow through copies, conversions
  and promoted variables. Never folded: division or remainder by 0 and `MIN / -1`
  (they raise SIGFPE), shifts by a count outside 0 to width − 1, a trapv operation
  (14k) whose result overflows (its trap must still happen; one that does not
  overflow is folded, and its trap edge goes with it), `clz`/`ctz` of 0, anything on
  `__int128`, and floating operations unless exact (D-151 choice 7). The front end
  already folds C constant expressions; what this adds is folding of 14k's checks
  and of values held in variables.
- **Dead-code elimination** (`slopcc/odce.c`). Blocks no path reaches are removed
  (the order of the others is kept, so the trap block stays last); an instruction
  whose result nobody reads is removed when that changes nothing but time (D-151
  choice 6), to a fixed point. Never removed: stores, calls, block operations,
  `va_start`, `__asm__`, volatile loads, terminators, trapv operations, a division by
  a divisor that is not a known constant other than 0 (and −1 when signed),
  floating arithmetic and conversions; an access with a memory order, a read of the thread
  pointer, and a trap with the code after it (below).
- **Register allocation** (`slopcc/opromote.c`, `slopcc/ra.c`, `slopcc/x86reg.c`).
  *Promotion*: a scalar automatic object whose every access is a whole load or store
  of one IR type, none volatile or with a memory order, never address-taken, never a block operand, an
  aggregate argument or the register save area of `va_start`, becomes a vreg (a store
  of a narrow value becomes an extension, as the load would read it). `long double`
  and `__int128` objects and every object of a function with `__asm__` stay in
  memory. *Coalescing*: within a block, a read of a copy reads its source while
  neither changed, and `t = OP ...; d = copy t` becomes `d = OP ...` when nothing reads
  `d` in between. *Linear scan* (Poletto and Sarkar, 1999) over intervals without
  holes, extended over the blocks a vreg is live into or out of (liveness by the
  backward data flow, visiting the blocks in postorder from the entry, so the passes
  are bounded by the loop nesting, not by the number of blocks; D-151 choice 20;
  memory capped at 32 MiB, choice 5): every integer vreg
  gets a register of the pool (`%r8`, `%r9`, `%r10` if it is not live across a call;
  `%rbx`, `%r12`–`%r15`, saved and restored when used), its frame home, or, for a
  vreg whose only definition is a constant, no storage at all (each use takes the
  constant). *Instruction selection* (D-151 choice 15): `x86reg.c` writes the integer
  instructions with their operands where they are (register, memory or immediate);
  everything else goes through x86.c's uniform sequences, whose operand helpers know
  the locations. The frame then has homes only for the vregs that need one (choice 16).

`volatile`: a volatile object is never promoted, a volatile load never removed, two
volatile accesses never merged; no pass moves an instruction, so none is reordered.
Structure copies stay inline, no function's size or frame layout of 14d changes
without `-O1`, and nothing introduces calls (`memcpy`, `memset`) or `_Thread_local`.
`slopcc -c` with `-O1` optimises as `-S` does: slopas gets the same text.

**14k's traps with `-O1`.** A check is a `brcmp` to the trap block, or an operation
marked trapv that jumps there on overflow. Folding removes a check only when its
operands are constants and it cannot fail; an operation that overflows on constants
keeps its trap; dead-code elimination never removes a trapv operation or a branch.
So no trap is lost; and since nothing is added to the IR but constants and jumps, none
is introduced. `slopcc-opt-test` checks both with case programs that trap
(`trap_kept`, `shift_trap`, `div_trap`), the IR dumps of `fold_checks`, and every
`-fsanitize` case program and fuzz case of 14k again with `-O1`; `mul_trap` and
`sub_trap` (`INT_MIN - 1`, `INT_MAX - (-1)` and the 64-bit `LONG_MIN - 1` keep their
trapv subtraction, the subtractions that reach exactly the limits are folded) cover
the overflow tests of the folder, `dead_trap` an unused overflowing addition.

### Atomic and thread-local objects, traps and file-scope `__asm__`

The branch was written before the thread features (D-200) came with 14d to 14k. What each
pass does with them, read from the code and checked by tests (2026-12-20; "before" is the
optimiser on the merged 14k, `f2216f27`):

| Pass | Atomic accesses (`load`/`store` with an order, `xchg`, `xadd`, `cmpxchg`) | Thread-local objects | Thread pointer, traps, 14k's checks on atomic pointers |
|---|---|---|---|
| shared: which vregs an instruction reads (`ir_for_uses`, `opt.c`) | **before: the operands of `xchg`, `xadd` and `cmpxchg` did not count as read**; now they do, and the function's `switch` has no default, so the compiler refuses a new operation it does not list | same as any address | they read nothing |
| promotion (`opromote.c`) | **before: an `_Atomic` local whose address is not taken became a vreg and its accesses vanished**; now one access with an order keeps the object in memory | never promoted (only automatic objects are) | no object |
| folding (`ofold.c`) | an access is never a constant and a load is never folded; only the stored value or the address may be a constant | `addr` of any object is no constant | `threadptr` is no constant; a check goes only when its operands are constants that pass it, and an address is none |
| coalescing (`opromote.c`) | renames vregs; moves, joins and removes no access | the same | the same |
| dead-code elimination (`odce.c`) | **before: an unused load with an order was removed**; now none is, `relaxed` included | an unused address goes; an unused plain load goes, as of any object | never removed; `trap` ends no block, so the code after it stays (D-144 choice 26) |
| allocation (`ra.c`) | operands are read where the IR reads them | an address held in a register or home is used later in the same function call, also after a call (see below) | constants are the only values computed again at their use |
| instruction selection (`x86reg.c`) | **before: a `seq_cst` store was a plain `mov`**; now x86.c's `xchg` is used at every level | **before: the address was `leaq %fs:x@tpoff, r`, which is the offset without the thread pointer (both assemblers refuse it)**; now `movq %fs:0, r` and `addq $x@tpoff, r`, as without `-O1` | x86.c's code |

There is no pass that could do the rest: `-O1` has no store elimination, no forwarding of
a stored value to a load, no common subexpressions, no loop transformation, no peephole
over memory, and no pass moves an instruction. An access therefore keeps its width, its
number and its place among all others, volatile or not. `cmp` and `add` take a memory
operand only for a vreg's home, never for an object of the program.

*What is relied on for a thread-local address.* It is no link-time constant: it is
computed where the source takes it and may then stay in a register until the function
returns. That is right as long as one call of a function runs on one thread from beginning
to end, which holds for the kernel's threads; a user-level scheduler that moved a running
function to another thread would break it.

*File-scope `__asm__`* is written by the code generator in source order between the
functions and objects at every level; no pass sees it.

The tests that pin this are `slopcc-opt-test`'s cases `atomic`, `atomic_checks`,
`threadlocal`, `trap_order` and `file_asm`, its 1,820 generated accesses (`atomics()`:
width × order × kind of object × used or not, each the one instruction expected, GNU
`as`'s and slopas's objects equal; the 64-bit stores include a constant outside 32 bits)
and `tests/slopcc/optkeep.py`, which compares the IR dump and the assembly with and
without `-O1`: in every block that is left, the same atomic and volatile accesses, stores,
calls, block operations, traps and reads of the thread pointer in the same order, and the
same text outside functions. The assembly comparison checks locked instructions, traps
and fences with their operands, every store outside the frame and every surviving load by
mnemonic and memory operand, with 21 self-test cases. It runs on every
case program, on every C source of Slopinux (`SLOPCC_OPT=-O1 make
slopcc-codegen-sources`) and on every unit of the fuzzer (`slopcc-codegen-fuzz-opt`, whose
programs also hold atomic and thread-local objects and the builtins). 14f's programs with
contending threads, the structure-argument case `argvalue` and the trap cases run at `-O1`
in `slopcc-opt-suites`; threads under an emulator prove little about atomics, so CI's
x86-64 runners decide there.

Each of the five faults was put back alone; the new tests that fail:

| Put back | Fails |
|---|---|
| the operands of `xchg`, `xadd`, `cmpxchg` not read | `atomic` (4 checks), `atomic_checks` (4) |
| a local with ordered accesses promoted | `atomic` (2), `optkeep.py` |
| an unused load with an order removed | `atomic` (2), the generated accesses (3), `optkeep.py` |
| a `seq_cst` store as `mov` | `atomic` (2), the generated accesses, `optkeep.py` |
| `leaq` of a thread-local object | `threadlocal` (8), the generated accesses |

`trap_order` and `file_asm` passed before the fixes too: nothing was wrong there.

### What slopcc emits with -O1

Registers new with `-O1`: `%rbx` and `%r12`–`%r15` in all four widths, the 8 and 16-bit
names of `%r8`–`%r10`, and `%r10d`. The forms `x86reg.c` writes beyond x86.c's
sequences, by the code that writes them (L is `l` or `q`, r a register, m a memory
operand, i an immediate; some of them, such as `addq i, r` for the stack pointer,
already appear without `-O1`):

| Code | Forms |
|---|---|
| binary operations | `addL`, `subL`, `andL`, `orL`, `xorL` with `i, r` and `m, r`; `imulL m, r` (no immediate form, D-151 choice 12) |
| division | `divL m`, `idivL m` (the divisor in its home) |
| shifts | `shlL`, `sarL`, `shrL` with `i, r` |
| compares | `cmpL i, r`, `cmpL m, r`, `cmpL r, m`, `cmpL i, m`; `seta` (an unsigned `>` after the operands were swapped to put a constant second) |
| stores | `movb i, m`, `movw i, m` (a constant stored in a byte or word, written as the unsigned value of the stored bytes: `movb $137`, not `$-119`) |
| extension | `movslq m, r` |
| callee-saved registers | `movq %rbx, N(%rbp)` and back, the forms 14d already writes for other registers |

Measured (2026-12-13): the assembly files of the slopcc build (`build/slop` and
`build/slop-O1`, 257 each) and of the stage-2 trees (`build/slop-stage2-O0` and `-O1`,
128 each) have 117 distinct forms (mnemonic and operand kinds) at `-O0` and 156 at
`-O1`. The 39 that appear only at `-O1`: `addl i/m, r32`, `addq m, r64`, `andL i/m, r`,
`orl i, r32`, `orq i/m, r64`, `subl i/m, r32`, `subq m, r64`, `xorL i/m, r`, the eight
`cmpL` forms of the table, `divq m`, `idivq m`, `imulL m, r`, `movb i, m`, `movw i, m`,
`movslq m, r64`, the six shifts with an immediate and `seta`; no `-O0` form disappears.
The independent review of PR #221 counted 41 in its own corpus (382 files, its
immediates classed as 8-bit, 32-bit or unsigned 32-bit, then merged). It names as the
difference `movl i, r32` with an immediate above 2^31 − 1 and `addq i, r64` with a
32-bit immediate (forms `-O0` writes only with small immediates), and found no
`seta`. Both counts come from tools outside the tree and are not checked by a test.
slopas assembles them as GNU `as` does: all 770 of those files give objects equal to
GNU `as`'s under `tests/slopcc/as_elf.py`'s comparison.

Measured again with the thread library and the UBSan builds (2026-12-20; 572 files of
each slopcc build, 140 of each stage-2 tree; jumps and calls not counted): 121 forms at
`-O0`, 163 at `-O1`. New since the first count and only at `-O1`: a constant stored into a
thread-local object, `movb`, `movl` and `movq` with `i, %fs:m`. `slopcc-libc-compare` on
the `-O1` build found all 572 objects equal to GNU `as`'s.

### Tests

| Target | What it checks |
|---|---|
| `slopcc-opt-test` (`tests/slopcc/test_opt.py`) | 31 case programs (`tests/slopcc/opt/*.c.in`), each built six ways (`-O0`, `-O1`, and `-O1 --opt-passes=` `fold`, `dce`, `regalloc`, `fold,dce`), assembled by GNU `as` and by slopas (each slopas object must equal GNU `as`'s under `tests/slopcc/as_elf.py`'s comparison: GNU `as` takes some operands slopas rejects, such as `movb $300` with a warning), and run: output and status must be the `.out` file's and the `status:` directive's every way; `ir` and `asm` directives check the IR dump and the assembly of a function in a given build (`has`/`lacks` a regular expression); four golden IR dumps (`fold.ir`, `fold_checks.ir`, `dce.ir`, `regalloc.ir`) show before and after for each transformation; slopcc-ubsan `-O1` must write slopcc `-O1`'s assembly. The negative cases: `volatile`, `address` (address-taken variables), `across_calls` (more values live across calls than callee-saved registers, with a callee that clobbers `%r8`–`%r11`), `asm`, `variadic`, `x87`, `int128`, `bitfield`, `narrow`, `pun` (a byte read both signed and unsigned), the traps (`trap_kept`, `shift_trap`, `div_trap`, `dead_trap`: an unused overflowing addition), `nofold` (shifts by the width or more, division by 0, `MIN / -1`, `clz`/`ctz` of 0: never folded), `dce_float` (unused floating arithmetic kept), `imul` (no immediate form), `mul_trap` and `sub_trap` (overflowing products and differences of constants keep their checks), `narrow_store` (folded constants stored into bytes and words, as the stored bytes), `memcpy_size` (a computed `__builtin_memcpy` size used only as the size is kept), `store_wide` (a 64-bit atomic store of a constant outside 32 bits is `movabsq` + `movq`, never two `movl`) and `unused_pointer` (an unused read of the thread pointer stays) since issue #386. Since 2026-12-20 also `atomic`, `atomic_checks`, `threadlocal`, `trap_order`, `file_asm`, 1,820 generated atomic accesses and `optkeep.py` on 93 case sources ("Atomic and thread-local objects" above). Then the options (the default is `-O0`, `-O` is `-O1`, the last counts, eight other levels refused, bad `--opt-passes` refused), a folding table of 6,535 integer expressions without undefined behaviour (every C operator on the edge values of `int`, `unsigned`, `long`, `unsigned long` and the narrow types; each in its own function, its variables promoted so that only `-O1` folds them; values printed and compared with the `-O0` build's) and two floating tables: 19 expressions that must fold (no floating instruction left) and 15 that must not (the operation named stays) |
| `slopcc-codegen-fuzz-opt` | 14d's code generator fuzzer in a mode of its own: each of 10,000 programs (seed 14) built with slopcc `-O0` and `-O1`, both run; output and status must agree, `optkeep.py` must find no difference in what `-O1` may not touch, and slopcc-ubsan `-O1` must give slopcc `-O1`'s assembly |
| `slopcc-opt-suites` | eleven slopcc suites again with `SLOPCC_OPT=-O1` (added to every slopcc compile they make, except where they pin `-O0` output: golden dumps and the register-choice checks): `slopcc-run-test`, `slopcc-abi-matrix`, `slopcc-codegen-test`, `slopcc-codegen-sources`, `slopcc-float-consts`, `slopcc-codegen-fuzz` (10,000 programs, GCC's output the oracle), `slopcc-ubsan-test`, `slopcc-ubsan-fuzz`, `slopcc-ubsan-sources`, `slopcc-libc-math`, `slopcc-ubsan-libc` |
| `qemu-insn-count-test` (`tests/slopcc/insn_count_test.py`) | the counter on a probe in assembly (`tests/slopcc/insn-count/probe.s`) whose instruction count is known by construction: 2,006 instructions, 2,010 with one argument (a `rep movsb` counts as one); the program's status passes through; error cases; three runs equal; the work of liveness: on a function of 2,000 blocks each jumping back to the one before it, 1,500 variables live along the chain, `slopcc -S -O1` must execute fewer than 4 times the instructions of `-O0` (D-151 choice 20); a wrapper emulator (`QEMU_USER`) that logs its arguments and execs the real emulator runs every counted phase, including `opt_gain.py`'s compile and assemble phases for both stage-2 levels, while `QEMU_USER` is not passed to the guest |
| `qemu-insn-count-check` | the plugin compiled against QEMU's real `qemu-plugin.h` with static assertions on what it declares itself (needs the glib headers) |
| `slopcc-opt-gain` | criterion 12.6 (below); fails below either threshold |
| `slopcc-build-check-test` | eight cases more: `-S -O1`, `-S -O0` and `-S UBSAN_FLAGS -O1` accepted; `-O2`, `-O1 -O1`, `-O1` after `-I`/`-D`, `-O1` before the UBSAN words and `-O1` in the `-E -P` form refused (D-151 choice 10) |

All are in `make check`.

### The instruction counter

`scripts/qemu-insn-count.c` is a QEMU TCG plugin (API version 7), original Slopinux
code and a build-time tool: it declares the few API functions it uses itself (no
glib, no libc), adds 1 to a counter inline for every guest instruction translated, and
at exit writes `insns: N`. `scripts/count-insns.sh [-o FILE] COMMAND...` runs a command
under `qemu-x86_64 -plugin` and prints the count (to FILE, or to standard error); the
command's input, output and status pass through; status 125 when the emulator or the
plugin fails. User mode only, so only user-space instructions are counted. A program
that forks gives one count per process and is refused (libc-test, for example); the
workload's programs do not fork. `QEMU_USER` selects the emulator on the host (default
`qemu-x86_64`) and is removed before the guest starts, so the guest environment stays
fixed; the counted runs of `opt_gain.py` and `insn_count_test.py` pass it in theirs.

Deterministic: the count depends only on the program, its arguments, its environment
and the files it reads. Each counted run gets a fixed environment (`env -i` plus what
the shell adds: `PWD`, `SHLVL`, `_`) and a fresh output path (slopcc runs 74
instructions more when its output file already exists). Demonstrated on 2026-12-13
with QEMU 11.1.4 (the dev image): `slopcc -S sloplibc/... ofold.c` counted 34,250,052
instructions on three runs in one container; three fresh containers counted
34,250,046 each with the output created, two counted 34,250,120 with it existing (the
difference is the environment's `PWD` and the existing file); `-seed` and `-B`
options of QEMU change nothing. The count follows slopcc's own code: after the merge
of 14k it was 34,249,444, after the liveness change of the review round 34,326,254
(`qemu-insn-count-test` on three runs). The test checks that the runs agree, not a
number. A count is also only valid for one QEMU version: CI installs Arch's current
`qemu-user`, a rolling release, whose translation and counting of some instructions
(`rep` string instructions among them) can change (D-151 choice 22).

Dependencies: `qemu-user` (`qemu-x86_64`) at test time; the plugin header is not needed
to build the plugin (only for `qemu-insn-count-check`). CI installs `qemu-user`.

### The measured gain (criterion 12.6)

`make slopcc-stage2` builds the stage-2 compiler and assembler twice
(`build/slop-stage2-O0` and `-O1`): slopcc's and slopas's sources, and a sloplibc,
compiled by the GCC-built slopcc with `-O0` or `-O1`, assembled by slopas, linked by
slopld, through 14i's driver (every command one of the fixed forms, the replay
reproducing every file from a copy of the directories `slopcc sloplibc slopinit
sloplog scripts`; D-151 choices 9, 10 and 24). `make slopcc-opt-gain`
(`tests/slopcc/opt_gain.py`) runs the owners' workload on both: the stage-2 slopcc
compiles each of the 68 C sources of `libsloplibc.a` (59 before the thread library) with
the slopcc build's options (no `-O`, the default), the stage-2 slopas assembles the output;
each of the 272 runs is counted on its own, the counts are added. Before the numbers count, both trees must
verify, and every assembly file and object must be the same from both stage-2 builds
and from the GCC-built tools.

| | `-O0` build | `-O1` build | |
|---|---|---|---|
| slopcc runs | 5,214,696,887 instructions | 1,720,790,118 | 3.030× fewer |
| slopas runs | 5,153,175,341 | 1,747,053,526 | 2.950× fewer |
| **together** | **10,367,872,228** | **3,467,843,644** | **2.990× fewer** (threshold 2×: met) |
| **`.text` of slopcc** | **1,444,076 bytes** | **521,934 bytes** | **63.9% smaller** (threshold 25%: met) |
| `.text` of slopas | 406,161 bytes | 140,588 bytes | 65.4% smaller |

Measured on 2026-12-20 with the thread library in the workload and the thread features in
both tools. For comparison, the GCC `-O2` build of slopcc has a `.text` of 351,633 bytes.
Every count per source is in `build/reports/slopcc-opt-gain.txt`.

The history of the number, with 59 sources (2026-12-13): repeated in a fresh
container after the merge of 14k (the stage-2 trees rebuilt, 1 min 49 s for the whole
target): all 236 counts identical to the first run's. Repeated after the liveness change
of the review round (1 min 19 s): the same 236 counts (the workload runs the stage-2
slopcc without `-O`, so liveness does not run), and the sizes above, which grew with
slopcc's code (before: 1,352,252 and 485,866 bytes, GCC `-O2` 327,135). Repeated after
the merge of 14k at `d971c03f`, which brings the maintainer-review fixes of slopas (14g:
a section name used as a symbol is refused, checked after the last line; unreferenced
undefined `.weak` symbols are not written) and of the build driver (14i: the replay
from a copy of the source directories) (45 s): the slopas runs execute more
instructions (−O0 4,190,691,095 → 4,275,607,730; −O1 1,437,943,457 → 1,462,003,868),
slopcc's nearly the same (4,351,426,881 → 4,351,440,255; 1,439,992,816 →
1,439,997,532); together 8,542,117,976 → 8,627,047,985 and 2,877,936,273 →
2,902,001,400, 2.968× → 2.973×; `.text` of slopcc 1,355,377 → 1,357,197 and 486,622 →
487,172 (64.1% both), GCC `-O2` 327,711 → 328,159.

All counts here are from QEMU 11.1.4 (the dev image, `slopinux-dev:qemu-user`). CI
installs Arch's current `qemu-user`, a rolling release, so the exact counts can differ
there; `slopcc-opt-gain` enforces the two thresholds, not these counts (D-151 choice
22).

### Context: what -O1 changes elsewhere

Measured 2026-12-13 in the dev container (Rosetta 2 unless `qemu-x86_64` is named), on
the slopcc build at `-O0` (`build/slop`) and `-O1` (`SLOPB_OPT=-O1`, `build/slop-O1`):

- **Frames.** `sh_p_compound` 1,208 → 56 bytes (GCC `-O2`: 104), `sh_eval` 1,224 →
  104, `parse_top` 7,096 → 6,232; all 3,786 functions: 17,421,888 → 16,012,880 bytes.
  The three slopsh tests that overflow a 1 MiB stack at `-O0` (D-149 open question A)
  pass at `-O1`.
- **`slopsh-test-slopcc`** (183 tests; after the merge of 14k at `77dfc3b9`, which
  builds `slopsh-fault-test`): at `-O0` 13 failures with subtests, the 6 of the GCC
  build (`dot_errors`, `editor_completion`, `glob_wildcards_brackets_and_order`,
  `pipeline_setup_failure...`, `script_source_is_not_a_user_descriptor`, `test_files`,
  which fail on the GCC build too in this container) and the 7 small-stack subtests (`deep_recursion_through_nested_bodies` ×3,
  `eval_and_dot_nesting_with_a_small_stack` ×3, `nesting_limits_with_a_small_stack`);
  at `-O1` the GCC build's 6 only. 44.5 s and 39.7 s (measured while the mutation check
  ran; before the merge, alone, with five tests erroring on the missing
  `slopsh-fault-test`: 96 s and 40 s, and the GCC build 73 s).
- **libc-test** under `qemu-x86_64`: `libc-test-debug` 32.7 s → 17.1 s (GCC's
  `libc-test-ubsan-debug`, the GCC build's nearest program, 15.6 s); `libc-test` 4.4 s →
  3.9 s (GCC 1.9 s); the same output and status from all.
- **journal-fuzz** (`journal-fuzz-debug` and `journal-fuzz`, 10,000 cases each): 41 s →
  20 s (the GCC build's three builds: 24 s); PASS on all.
- **slopcrypto.** No constant-time claim is made. The optimiser cannot turn a
  branch-free construct into a branch: `x86reg.c` writes a conditional jump only for
  an IR `br` or `brcmp`, which exist before optimisation, and folding only turns a
  branch into a jump. Measured: no function of the build has more conditional jumps at
  `-O1` than at `-O0`; slopcrypto's 190 functions have 360 at both. The constant-time
  audit (`slopcrypto-test-slopcc`) fails at both levels with the same 32 problems
  (D-149 choice 4: the 128-bit shift expansion, no inlining, `?:` as branches).
  Throughput: AES-GCM 0.3 → 2.8 MB/s, ChaCha20-Poly1305 5.0 → 63.6 MB/s.

### The slopcc build at `-O1` (2026-12-20)

`make SLOPB_OPT=-O1 slopcc-libc` now builds sloplibc with its thread library, every
component and the UBSan builds: the same 1,848 commands, 1,270 replayed files and audited
programs as without `-O1`. Nothing had to be added by hand: every list is 14i's to 14k's,
and the stage-2 source list is derived from the link lists, so `slopcc/driver.c` and the
thread library's sources came in by themselves. `slopcc-libc-compare` on it passes with
**no allowance of its own**: the named exceptions of the unoptimised build are enough. Two
names were shared by the two builds and are now apart: the UBSan suites' run tree
(`build/slop-O1-ubsan`) and the audit logs.

**slopsh's tests run whole on this build** (the owners' decision of 2026-12-19, question
329.b: no change to the compiler). `make slopcc-slopsh-opt-test` makes the `-O1` build and
runs `slopsh-test-slopcc` and `slopsh-test-ubsan-slopcc` on it with nothing left out; it is
the last step of the CI job `make slopcc-components-test`. The three tests with a 1 MiB
stack (`test_deep_recursion_through_nested_bodies`,
`test_eval_and_dot_nesting_with_a_small_stack`, `test_nesting_limits_with_a_small_stack`)
pass there, plain and UBSan. The unoptimised build still leaves them out by name
(`SLOPSH_SLOPCC_LEFT_OUT`). Of the 183 tests 6 fail in the dev container, in both suites,
and the same 6 fail on the GCC build there.

**slopcrypto's branch audit does not run on the `-O1` build** in any target of `make
check` or CI, and none was added. `slopcrypto-branches-slopcc.txt` is a review of the
unoptimised output, so `make SLOPB_OPT=-O1 slopcrypto-test-slopcc`, by hand, says nothing
about the `-O1` code: that would need a reviewed list of its own.

**Run times at `-O1`.** The steps that have a fixed time limit, each alone, one after
another, without a limit (elapsed seconds; the first two rows while another container
kept the machine busy, with the same processor time as elapsed time; Rosetta 2 in the dev
container, libc-test under `qemu-x86_64`, where all three builds fail the same checks):

| Step (the limits of GCC's build and of slopcc's) | GCC | slopcc | slopcc `-O1` |
|---|---|---|---|
| `slopcrypto-test`, whole run (120 s, 1,200 s) | 1.7 | 80.6 | 17.2 |
| one password hash, `slopuser passwd` (15 s, 330 s, with a 1 s lock wait) | 0.3 | 11.2 | 2.2 |
| one password hash, `passwd` (the same) | 0.3 | 11.3 | 2.2 |
| `journal-fuzz-debug`, 10,000 cases (90 s, 600 s) | 3.8 | 31.7 | 7.0 |
| `slopsh-fuzz`, 12,288 inputs, UBSan build (90 s, 300 s) | 126.6 | 171.1 | 152.8 |
| `libc-test-debug`, one run (360 s, 2,670 s) | 15.6 | 86.1 | 29.4 |

**The time limits of the `-O1` runs (2026-12-20).** The rule is §16's and §17's: a limit is
4 times the slowest time measured on the slowest supported host (D-081), and each build has
its own (D-191).

- *The `-O1` build's host suites* run through the `*-slopcc` and `*-ubsan-slopcc` targets, so
  they have the limits of the unoptimised build, which are long enough for faster code.
  They were not shortened (D-151 choice 30).
- *Every other limit a run with `-O1` meets* was checked in the test VM of D-070 (TCG, 2 CPUs,
  1 GB), one run at a time with no other container running, 2026-12-20, 14:05 to 14:35 (the
  host's clock). The VM's speed varies between sessions, so compare these numbers with each
  other only. All of these hold, and none was changed:

| Suite | Limit | Slowest step it bounds | Seconds | 4 x |
|---|---|---|---|---|
| `slopcc-slopsh-opt-test`, the three tests with a 1 MiB stack that run on no other slopcc build | 20 s | one shell, plain (UBSan 0.19) | 0.25 | 1.0 |
| the same, plain, every other run of the shell | 15 s | `test_read` | 0.81 | 3.2 |
| the same, UBSan | 30 s | `test_glob_errors` | 1.09 | 4.3 |
| the same, both, a wait at the terminal | 5 s | a completion hook stopped after 1 s | 1.06 | 4.2 |
| the same, both, other fixed limits | 5 s, 60 s | `test_test_files`; `test_job_table_limit_and_many_job_operands` | 0.17; 0.57 | 0.7; 2.3 |
| `slopcc-opt-test` | 120 s | `as` on the folded-expression table | 2.91 | 11.6 |
| `qemu-insn-count-test` | 600 s | `slopcc -S -O1` on the jump chain under `qemu-x86_64` | 8.31 | 33.2 |
| `slopcc-codegen-fuzz-opt`, its largest unit | 300 s | `as` on the unoptimised text (`slopcc-ubsan -S -O1` 20.5) | 20.7 | 83.0 |
| the same, a generated program's run | 60 s | the unoptimised build | 6.46 | 25.8 |
| `slopcc-abi-matrix` with `-O1` | 600 s | `slopcc-ubsan -S -O1` (a program's run 3.56) | 15.9 | 63.4 |
| `slopcc-codegen-sources`, `slopcc-ubsan-sources` with `-O1` | 300 s | `slopcc -S -O1` on `libc-test-mtrans.c`, the slowest source | 7.64 | 30.6 |
| `slopcc-libc-math` with `-O1` | 300 s | one libc-test run | 5.88 | 23.5 |
| `slopcc-codegen-test` with `-O1` | 300 s | the memory-limit case | 4.07 | 16.3 |
| `slopcc-float-consts` with `-O1` | 300 s | `slopcc-ubsan -S -O1` | 1.03 | 4.1 |
| `slopcc-run-test` with `-O1` | 120 s | the `int128` program (compiling takes 0.43) | 1.04 | 4.2 |

`slopcc-ubsan-test` and `slopcc-ubsan-fuzz` with `-O1` were timed in the dev container only:
at most 0.15 s for a compile (120 s) and 0.04 s for a case (30 s); so was the `make -pq` with
which `slopcc-codegen-sources` and `slopcc-ubsan-sources` start (2.4 s of 300 s; their time
for a source is above). `slopcc-codegen-fuzz` with
`-O1` runs slopcc on units of the same generator as `slopcc-codegen-fuzz-opt`.
`slopcc-ubsan-libc` with `-O1` has the unoptimised build's 5,190 s and tags and was not
measured. `slopcc-opt-gain`, `scripts/count-insns.sh` and `scripts/slopcc-build.py` have no
limit.

**Four original limits fell short of 4 times, all for GCC compiling a test program**, with or
without `-O1`: `slopcc-codegen-fuzz` (300 s; 381.4 s there), `slopcc-abi-matrix` (600 s; 382.9)
and `slopcc-run-test` (120 s; 31.0), measured on 2026-12-20 by 14m's agent and reported, and
`slopcc-ubsan-test` (120 s; the generated file of float-to-integer bounds needed 49.9, 38.3
and 36.3 s in three runs here, the first with a cold cache). They are limits of lower layers
for GCC's work, raised since in #395 (docs/TESTING.md).

### Mutation check

48 mutants of 14l's files (2026-12-13, x86-64 dev container), each in an isolated copy
of the tree under `build/` (never committed): one exact change, slopcc and
slopcc-ubsan rebuilt, then `slopcc-codegen-test` with `-O1`, `slopcc-codegen-fuzz-opt`
(1,000 programs), `slopcc-run-test` with `-O1` and `slopcc-opt-test`, cheapest first,
until one fails. Seven mutants did not compile at first (an unused variable or
function under `-Werror`) and were rewritten to keep the same fault. Ten survived the
first round: five of them got a case that fails with the mutant and passes without it
(`nofold`, `dead_trap`, `dce_float`, `pun`, `imul`), and so did two of the rewritten
mutants, which survived the second round (`fold_chain`, `mul_trap`). After the
independent review of PR #221, three more (the review's two killable survivors and the
word-store twin of the byte-store mutant), each run against `slopcc-opt-test` alone
and each failing it through a case added for it (`sub_trap`, `memcpy_size`,
`narrow_store`). The fates, with the first suite that failed:

| Mutant | File | Killed by |
|---|---|---|
| a trapv addition folded even when it overflows | `ofold.c` | opt-test, `fold_checks.ir` |
| `INT_MIN / -1` folded | `ofold.c` | opt-test, `div_trap` |
| a shift by the width folded | `ofold.c` | opt-test, `nofold` (added) |
| unsigned `<` folded as signed | `ofold.c` | opt-test, the 6,535-value folding table |
| an `int` result kept zero-extended | `ofold.c` | opt-test, `fold_chain` (added) |
| `>>` of a negative value folded as a logical shift | `ofold.c` | fuzz-opt |
| a vreg with several definitions taken as a constant | `ofold.c` | fuzz-opt |
| a double NaN compared at compile time | `ofold.c` | opt-test, the floating tables |
| an inexact integer-to-floating conversion folded | `ofold.c` | opt-test, the floating tables |
| `double` narrowed to `float` at compile time | `ofold.c` | opt-test, the floating tables |
| a folded branch goes the wrong way | `ofold.c` | fuzz-opt |
| a trapv product of exactly `INT_MAX + 1` folded | `ofold.c` | opt-test, `mul_trap` (added) |
| the sign test of a trapv subtraction inverted (`INT_MIN - 1` folded) | `ofold.c` | opt-test, `sub_trap` (added after the review; before it only `slopcc-ubsan-test` with `-O1` failed) |
| `clz` of a 32-bit value counted in 64 bits | `ofold.c` | run-test, `gnubuiltins` |
| an unused volatile load removed | `odce.c` | opt-test, `volatile` |
| an unused trapv operation removed | `odce.c` | opt-test, `dead_trap` (added) |
| an unused division by an unknown divisor removed | `odce.c` | opt-test, `div_trap` |
| an unused signed division by −1 removed | `odce.c` | opt-test, `div_trap` |
| trap edges not followed (the trap block counted unreachable) | `odce.c` | opt-test, `fold_checks.ir` |
| unused floating `+ - *` removed | `odce.c` | opt-test, `dce_float` (added) |
| an address-taken object promoted | `opromote.c` | fuzz-opt |
| a volatile object promoted | `opromote.c` | opt-test, `volatile` |
| a byte read both signed and unsigned promoted | `opromote.c` | opt-test, `pun` (added) |
| a copy's source read after it changed | `opromote.c` | fuzz-opt |
| a caller-saved register across a call | `ra.c` | fuzz-opt |
| intervals not extended over the blocks they are live out of | `ra.c` | fuzz-opt |
| a call argument in `%r8` or `%r9` | `ra.c` | fuzz-opt |
| `%r8` or `%r9` taken before the parameters are read | `ra.c` | fuzz-opt |
| a callee-saved register used without saving it | `ra.c` | fuzz-opt |
| a spilled interval left among the active ones | `ra.c` | fuzz-opt |
| the operand of `itof` given a register | `ra.c` | fuzz-opt |
| no function gets registers (the liveness cap at 0) | `ra.c` | opt-test, `across_calls` |
| `imul` with an immediate | `x86reg.c` | opt-test, `imul` (added) |
| `sub` with its operands swapped | `x86reg.c` | fuzz-opt |
| a swapped compare keeps its condition | `x86reg.c` | fuzz-opt |
| `test` on a memory operand | `x86reg.c` | fuzz-opt |
| `int` to `long` extension with the wrong sign | `x86reg.c` | fuzz-opt |
| callee-saved registers not restored | `x86reg.c` | fuzz-opt |
| a negative 64-bit constant loaded with `movl` | `x86reg.c` | fuzz-opt |
| unsigned division with a sign-extended dividend | `x86reg.c` | fuzz-opt |
| a branch on a 64-bit home tests 32 bits | `x86reg.c` | fuzz-opt |
| a binary result not stored | `x86reg.c` | fuzz-opt |
| objects promoted in a function with `__asm__` | `opt.c` | opt-test, `asm` |
| the byte count of `copyn` not a use (a computed `__builtin_memcpy` size removed) | `opt.c` | opt-test, `memcpy_size` (added after the review: the copy then moves nothing) |
| a store made removable | `odce.c` | **survives**: equivalent (only an instruction with a result is ever considered, and a store has none) |
| a constant stored into a `char` object taken as already narrowed | `opromote.c` | **survives**: not reachable from C (the front end converts a constant to the object's type before the store, so it is always in range) |
| a value of another width stored into a narrow object taken as already extended | `opromote.c` | **survives**: reachable (the review's probe: `short s = gu[k]` with `unsigned char gu[]` stores a `load.1z` straight into a 2-byte object), but harmless in every form found: the value has the range of a narrower type, so it is already canonical for the wider object; a wider value stored into a narrower object gets an extension first |
| a value computed into its copy's destination while that is still read | `opromote.c` | **survives**: no C program found that reaches the guard (copy propagation runs first and removes the pattern in every form tried); kept as a safety condition |
| a byte store of a constant not masked to 0-255 | `x86reg.c` | opt-test, `narrow_store` (added after the review), but only through an `asm` assertion on the spelling (`movb $137`; the mutant writes `$-119`): **equivalent in behaviour** |
| a word store of a constant not masked to 0-65535 | `x86reg.c` | the same: `movw $39031` against `$-26505`, **equivalent in behaviour** |

The review of PR #221 called the byte-store mutant not equivalent: folding would give
a byte store of `x + 1` with `x = 299` the immediate 300, which GNU `as` truncates with a
warning and slopas rejects. Checked with both masks removed: the review's probe gets
`movb $44`, `movb $24`, `movw $4763`, the same as with the masks. An independent
re-check (2026-12-13) built both mutants on `58f766ba` and `6857a2b1` and confirmed
this: 600 random programs with 1,531 narrow stores and hand probes gave no immediate
outside what slopas accepts and no byte difference, so the review's claim was wrong.
The front end converts a value to the object's type before a narrow store, and folding
keeps the result in the range of that type, so the stored constant is a value of the
object's type, always between −128 and 255 (−32,768 and 65,535): the range slopas
accepts for `movb` (`movw`), in which both assemblers encode a value as its low 8 (16)
bits. (This sentence first said −128 to 127 and −32,768 to 32,767, which was wrong:
without the masks `narrow_store` itself gets `movb $255` and `movw $65535`; the
re-check pointed it out.) With the mutants, every `slopcc-opt-test` build was
assembled by slopas and every object was GNU `as`'s.

48 mutants. 44 fail a suite, two of them (the store masks) only through an assertion
on the assembly text. Of the 4 survivors, one is equivalent, one cannot be reached
from C, one is reachable but harmless in every form found, and one guards a pattern no
program the agent or the review could write reaches.

### Bugs found in earlier sub-items

No miscompilation, assembler or linker difference in 14a to 14k was found by the `-O1`
runs of every slopcc suite, the component suites on `build/slop-O1` and the stage-2 builds.
One fault in a test of 14f, reported and not changed here (fixed in issue #383): when a
generated program runs out of time, `build_unit` in `tests/slopcc/codegen_fuzz.py`
returned two values where its caller takes three, so the suite stopped with a Python
error instead of naming the program.

### Not done in 14l

- The owners' answers to D-151's 30 numbered choices (28 is their own decision), among them where the dev
  container definition lives (choice 14: only CI installs `qemu-user`) and the
  instruction selector's share of the gain, which is not measured (choice 15).
- Optimisation is off by default (choice 1): every build, suite and golden file stays
  `-O0`, and the slopcc build is optimised only with `SLOPB_OPT=-O1`, which is not in
  `make check`. Of the components' suites only slopsh's run on it in CI (choice 29); the
  others, slopcrypto's branch audit among them, are run by hand only (choice 11).
- The exact instruction counts are QEMU 11.1.4's; CI installs a rolling `qemu-user`,
  and `slopcc-opt-gain` checks the thresholds only (choice 22).
- CI passed on `6857a2b1` (2026-12-13, all three jobs, the first full run for 14l):
  `slopcc-opt-test` PASS (1,151 checks, 26 case programs each built six ways),
  `slopcc-codegen-fuzz` with `FUZZ_OPT_DIFF` PASS (10,000 programs), `slopcc-opt-suites`
  PASS (11 suites with `-O1`), `qemu-insn-count-test` PASS (17 checks; `slopcc -S -O1
  slopcc/ofold.c` 34,326,254 instructions on each of 3 runs; the jump chain 201,469,715 at
  `-O0`, 494,175,100 at `-O1`), `slopcc-stage2-O0` and `-O1` PASS (390 recorded commands,
  261 files replayed each), `slopcc-opt-gain` PASS (both thresholds met with CI's
  `qemu-user`; its exact counts there are in a report inside the CI job, not quoted here).
  The `make check` job took 83 minutes (11:28:18 to 12:51:49 UTC; the root job 62),
  against 43 on 14i and 14j and 62 on 14k: which of 14l's targets belong in `make check`
  is for the owners (D-151 choice 13).
- Liveness has no time bound (choice 20): a function with deep loop nesting and many
  live variables can still take long at `-O1`.

## 19. Self-hosting (14m)

**Update (2026-12-20, #227):** 14l merged at `5ff749aa`, with everything the lower
layers gained: the thread features (D-200), sloplibc's thread library, `slopcc -c`
(`driver.c`) and the UBSan build of the components. slopcc, slopas, slopld and sloparc
compile themselves with no change of 14m's: the source list is derived from the GCC
build's objects, so `slopcc/driver.c` and sloplibc's `thread.c`, `mutex.c` and
`pthread.c` are in it. At `-O0` and at `-O1` stage 2 and stage 3 have the same 317 files
(4 tools, `libsloplibc.a`, 4 link maps, 154 objects, 154 assembly files) and the same 472
recorded commands, and the 16 tool binaries pass the ELF audit. `slopcc-libc-stage2`:
1,270 files and 1,848 commands the same. Dev container, 2026-12-20. Also:

- the stage-2 suites run in two CI jobs of their own ("Stage 2 runs every slopcc test"),
  with time limits of their own ("Time limits on stage 2");
- `slopcc-stage-ir` covers all 22 places whose order changes the IR (6 were missing) and
  the atomic builtins: each place taken back alone makes it fail (the 23rd hunk of the
  fix, `lmem.c`, changes no dump); 1,539 lines;
- `slopcc-selfhost-compare-test` plants 25 differences (20 before): one in each tool, in
  an object and an assembly file of sloplibc, two commands in the other order, paired
  empty, blank-command and truncated records and a missing record; three mutants of `compare` that
  survived before are caught;
- `slopcc-codegen-sources` and `slopcc-codegen-test` ran stage 1's slopas and `slopcc -c`
  also with `SLOPCC_TOOLS`; they run stage 2's now;
- `make SLOPB_OPT=-O1 slopcc-libc-stage2` compared the `-O1` build with an unoptimised
  one; it makes both at `-O1` now (`build/slop-O1-by-stage2`).
**Update (2026-12-17, #227):** the 29 sites below now sequence IR emission.
`make slopcc-stage-ir`, a prerequisite of `slopcc-libc-stage2`, compares
the GCC-built and self-built compilers' UBSan dumps for `tests/slopcc/stage-ir.c.in`
(member address, overflow builtin, wide integer arithmetic and conversion).
Before the fix the dumps first differed at byte 345, line 14; afterwards all
586 lines matched. `slopcc-libc-stage2` now passes (1,092 identical files,
1,585 matching commands), as do both `slopcc-selfhost` comparisons and
the 14 planted differences. The results below describe the original build.

**Initial state (2026-12-13):** implemented, not yet accepted (branch
`stage8-14m-slopcc-selfhost`, stacked on 14l; D-152). Stage 2 and stage 3 are byte
for byte the same at `-O0` and at `-O1`, and the first half of the row is met
locally. The second half ("stage 2 passes every slopcc test") was **not met** then: a bug in
slopcc (below, "Bug found") makes stage 2's output differ from stage 1's for UBSan
checks, `__int128` operations and the overflow builtins, so `slopcc-libc-stage2` and 9
of the 30 stage-2 suites fail on it, and 5 of the 11 at `-O1`. The bug is reported to
the owners, not fixed here. The agent's choices of D-152 await the owners.

### The three stages

| Stage | Tools | Made by | Linked against | Where |
|---|---|---|---|---|
| 1 | slopcc, slopas, slopld, sloparc | GCC, GNU as and ld (`-O2` with the project's flags; as before 14m) | GCC's `start.o` and `libsloplibc.a` | `build/bin` |
| 2 | the same four | stage 1's four tools, through 14i's driver (`scripts/slopcc-stage2.mk`, extended from 14l with slopld and sloparc) | the `start.o` and `libsloplibc.a` stage 1 compiled, assembled and archived in the same tree | `build/slop-stage2-O0`, `-O1` |
| 3 | the same four | stage 2's four tools, the same makefile and driver (`--tool NAME=build/slop-stage2-LEVEL/bin/NAME`) | the `start.o` and `libsloplibc.a` stage 2 made in the same tree | `build/slop-stage3-O0`, `-O1` |

Each stage-2 and stage-3 tree is one driver build (D-145): 472 recorded commands (159
`mkdir`, 150 `slopcc -S`, 4 `slopcc -E -P` for sloplibc's `.S` files, 154 `slopas`, 1
`sloparc`, 4 `slopld`; 2026-12-20) in an empty environment whose `PATH` holds only `mkdir` and the
four tools (43 forbidden names probed, none found), every command one of the fixed
forms, and a replay with the hashed tools that reproduces all 317 files. Stage 3 reads
the same source directories as 14l's stage 2 (`slopcc sloplibc slopinit sloplog
scripts`, D-151 choice 24; slopld's and sloparc's sources are in `slopcc/`): 399 files
hashed and copied for the replay, which passes from that copy alone. The only files a
stage takes from the stage before are its four tools, which the driver hashes as
tools (`--tool`); the stage's own `start.o` and `libsloplibc.a` are outputs of its own
build in its own tree. `-O1` trees
compile with `-O1` everywhere: stage 2 `-O1` by stage 1 with `-O1`, stage 3 `-O1` by
stage 2 `-O1` with `-O1` (D-152 choice 3).

### The comparison

`make slopcc-selfhost` verifies the four trees (`slopcc-build.py verify`), runs the
ELF audit (`scripts/elf-audit.py --map`) on their 20 program binaries (the four tools
and, since slopcc-001, `cc`) and then, for each
level, `scripts/slopcc-build.py compare STAGE2 STAGE3 --b-tools STAGE2/bin`:

1. both trees verified (their files are still those their builds checked);
2. the same set of files, and each byte for byte the same; a link map names its
   inputs by absolute path, so in `.map` files each tree's own path is first read as
   `DIR/`; nothing else is rewritten;
3. the two `commands.rec` records the same command for command (paths read the same
   way);
4. with `--b-tools DIR`: each `toolbin/` link of B leads to `DIR`'s file of the same
   name (stage 3's to stage 2's `bin/`); the tools of both trees are printed.

Result, 2026-12-13 (dev container), on the pre-merge head and again after the merge of
14l at `3652e93f` (which changed slopas and the driver; every stage rebuilt): ELF audit passed on the 16 binaries; at `-O0` and
at `-O1` alike, `PASS: 293 files byte-identical (4 (no suffix), 1 .a, 4 .map, 142 .o,
142 .s), the link maps after the tree paths; the same 436 recorded commands`, stage 3
made by stage 2's tools and stage 2 by `build/bin`'s. The 142 objects include
`start.o`; the archive is `libsloplibc.a`; the four binaries are the four tools.


### Tests

`make slopcc-selfhost-compare-test` (`tests/slopcc/selfhost_compare_test.py`) copies
the `-O0` stage-2 and stage-3 trees to `build/test/slopcc/selfhost-compare-test/`
(the tree paths in the record and the maps rewritten, the copy's tools relinked to the
copy of stage 2, `.built` rewritten), requires the comparison of the copies to pass,
then plants one difference at a time and requires it to fail with its message and pass
again once the difference is removed: a changed byte in each tool binary, a binary one
byte longer, the archive, `start.o`, an object and an assembly file of slopcc and of
sloplibc, a map, an extra file, a missing file, a changed recorded command, a dropped
one, two recorded commands in the other order, both records empty, both records
truncated before their final NUL byte, a missing record, stage
3's tools leading to stage 1's, one tool of stage 2's replaced, and a tree whose
`.built` no longer matches. A record that is missing or malformed must fail cleanly
with its message, not a traceback. PASS with the built trees: the control and 20 cases
(2026-12-20; 14 cases until then, 14 s with the trees built). #400 added the last three
record cases (23 in all), verified on synthetic tiny trees before the real stage-2 and
stage-3 trees are rebuilt and tested.

Mutation check of `compare`: seven hand-made mutants of the driver (no record check,
no tools check, files missing from B ignored, extra files in B ignored, maps skipped,
a prefix compared instead of the whole file, no verification), each killed by the
test; the driver restored and checked with `cmp` (pre-merge head).

### Stage 2 runs every slopcc test

`SLOPCC_TOOLS=DIR` points the slopcc suites at another `slopcc`, `slopas`, `slopld` and
`sloparc` (default `build/bin`; the 28 suite scripts and the `slopcc-fuzz` and
`slopas-fuzz` recipes read it); their UBSan builds (`slopcc-ubsan`, ...) stay
`build/bin`'s. 31 suites (30 before `slopcc-cc-test`) run with
`SLOPCC_TOOLS=build/slop-stage2-O0/bin`, and the
eleven of `slopcc-opt-suites` again with `SLOPCC_OPT=-O1` on stage 2. Since 2026-12-20
they are in CI jobs of their own, beside 14j's, and no longer part of `make check`,
which did not finish within the job's two hours with them (run 50022955417, 2026-12-17:
17 of the 30 suites done when it was cancelled). One job took 59 minutes on one runner
and 1 h 42 min on another ("Time"), so two share them: `make slopcc-stage2-suites` has
30 plain runs, `make slopcc-stage2-opt-suites` the eleven at `-O1` and the plain
`slopcc-codegen-fuzz`. Each suite is a target, `stage2-NAME` or `stage2-opt-NAME`: they
run side by side, a failure hides no other suite (`-k`), and each prints a `suite-time:`
line. Order in the first job: `slopcc-selfhost`, so that the stage 2 under test is the
one that equals stage 3; then `stage2-no-tools-NAME` for each of the 31, which requires
the suite to fail when `SLOPCC_TOOLS` names no directory; then the 30. The second job
runs `slopcc-codegen-fuzz` first and the eleven after it, because the two runs of a
suite use one scratch directory; with both targets as goals of one make, the first job's
runs come first. `make check` keeps the stage-1 runs, `slopcc-selfhost`,
`slopcc-selfhost-compare-test`, `slopcc-stage-ir` and `slopcc-libc-stage2`.

Not run with stage 2: `slopcc-parse-fuzz`, `slopcc-sema-fuzz` and `slopld-fuzz`
(in-process fuzzers of the GCC-compiled code, which run none of the four programs) and
`slopcc-opt-gain` (it measures the stage-2 trees; stage 1's slopcc and slopas only make
the output and the size it compares them with). `make slopcc-stage2-suites-check`
(`scripts/tests/stage2-suites-check.py`, in `make check`) reads make's database and fails
if a compiler suite of `make check` is neither in a job nor in its list of suites left
out with a reason, if a run is in both jobs, if two runs of one suite have no `.WAIT`
between them, if a job runs a suite on other tools than stage 2's or without stage 2's
time limits, if a suite's recipe or script names the GCC build's tools, if something a
suite is built from is not built before the suites start, if `ci.yml` has no job for one
of the targets, or if `slopcc-libc-stage2` would compare builds of two levels. It then
takes each run out of a copy of its job, and puts it into both, and requires the check
to notice.

### Time limits on stage 2

The first complete run of the suites on CI (run 50571674080, 2026-12-20) failed in two
fixed limits, 120 s for a `slopas` command and 900 s for a run of `libc-test.sh`; on a
faster runner (run 50576567369) every suite passed. The limits that depend on the build
are in `tests/slopcc/limits.py`, one column per build: with `SLOPCC_LIMITS` unset the
GCC build's limits, with `SLOPCC_LIMITS=stage2`, which the stage-2 recipes
set, stage 2's. Those follow D-081's rule: 4 times the slowest time of what the limit
bounds on the slowest supported host, rounded up to 30 s, at least 60 s. The host is the
test VM of D-070 (`qemu-system-x86_64`, TCG, 2 CPUs, 1 GB, 1.5 or 2.5 GB where 1 GB is
too little) on the development Mac, 2026-12-20, one run per step. No other measurement
ran beside the first three, at most one beside each of the others; other agents' containers
were running all the time.

| Limit | Bounds | GCC-built tools before #395 | Slowest, measured | 4 times | Stage 2 |
|---|---|---|---|---|---|
| `slopas-test` | one `slopas` command; slowest `memory-largest` (256 MiB filled byte by byte) | 120 s | 345.4 s | 1,381.5 | 1,410 s |
| `slopcc-codegen-test` | one command; slowest `memlimit.c` at `-O1` | 300 s | 225.9 s | 903.5 | 930 s |
| `slopcc-codegen-fuzz` (both fuzzers) | one command on a unit of 100 programs; slowest GCC on the largest unit (slopcc: 92.2 s) | 300 s | 381.4 s | 1,525.7 | 1,530 s |
| `slopcc-abi-matrix` | one command; slowest GCC on `a.c` | 600 s | 382.9 s | 1,531.8 | 1,560 s |
| `slopcc-run-test` | one command; slowest GCC on `int128.c.in` | 120 s | 31.0 s | 124.0 | 150 s |
| `slopcc-opt-test` | one command; slowest `fold-int.c` | 120 s | 30.5 s | 121.9 | 150 s |
| `slopld-test rescan` | the link of the bounded-rescan case | 60 s | 15.9 s | 63.7 | 90 s |
| `slopld-diff run` | one linked program's run; slowest `slopcrypto-test-ubsan` | 120 s | 37.0 s | 148.0 | 150 s |
| `slopcc-fuzz` | the whole preprocessor fuzzer | 600 s | 164.2 s | 656.7 | 660 s |
| `slopas-fuzz` | the whole comparison with GNU as | 1,200 s | 635.7 s | 2,542.6 | 2,550 s |

`slopcc-ubsan-libc` left the table on 2026-12-20, when 14k took the 1,292 s measured here
into its own limits: 5,190 s for one `libc-test.sh` and, by build tag, 120 to 1,980 s for
one program of it (§16 "The time limits"), where stage 2 had 1,710 s from a slowest run of
421.0 s. The programs it runs do not depend on the stage, so both builds of the tools now
have 14k's limits. Its other commands keep 900 s on stage 2 as well; the slowest,
`slopcc -S` on a source of libc-test, took stage 2's slopcc 4.9 s in the container, about
44 s in the VM by the factor below.

How the other limits were checked: every child process of 28 of the 30 suites (all but
`slopas-test` and `slopcc-ubsan-libc`) and of ten of the eleven `-O1` runs was timed once
in the container (the two program fuzzers with 400 of their 10,000 programs). In the VM
slopcc's commands took 7 to 9 times as long and GCC's 13 to 23 times, so slopcc commands
above 1/37 of their limit and GCC commands above 1/92 were measured there. The others keep
the rule with the limits as they are, by that estimate and not by a VM run each; the
fuzzer proper of `slopas-fuzz` was measured (27.8 s of 900 s), and so were GCC's compiles
of six case files of `slopcc-ubsan-test` (0.3 s of 120 s), but not of its generated file of
float-to-integer bounds (1.4 s in the container), which should have been: 14l measured
49.9 s for it in the VM (§18), and 4 times that is above the 120 s. That limit is 14k's, for
GCC's work on either stage, and was not changed here. The VM's image has no `cc1`, so its GCC ran the
container's, the same version. `slopcc-libc-math` fails in the container (Rosetta crashes
its programs); its compiles were timed before that.

Two things the measurements show besides:

- **Only part of this depends on stage 2.** GCC's compiles and the programs that
  `slopld-diff` runs are the same whichever build of the tools is under test, so the limits
  of `make check`'s own runs of `slopcc-codegen-fuzz` (381.4 s of 300 s), `slopcc-abi-matrix`
  (382.9 of 600), `slopcc-run-test` (31.0 of 120) and `slopld-diff` (37.0 of 120) break the
  rule as well. #395 applied the stage-2 limits to these four and set the
  `slopcc-ubsan-test` build limit to 210 s on both (4 × 49.9 s, rounded up).
- **The VM's speed varies.** GCC's UBSan debug build took 94 s in its memory-limited run
  where D-191 recorded 213 to 216 s on the same kind of host. At that speed a limit in
  this table would leave a factor of about 1.8, not 4; by D-081's rule a slower run recorded later
  raises a limit again.

What a hang costs now: at most 86.5 minutes in `slopcc-ubsan-libc` (33 for one hung
program), 42.5 in `slopas-fuzz`, 26 in `slopcc-abi-matrix`, 25.5 in the program fuzzers,
23.5 in `slopas-test` and 15.5 or less elsewhere, against 20 at most before. Each is
below the job's two hours, but a hang that shows in both runs of `libc-test.sh` reaches
the job's limit first.

`make slopcc-limits-test` (`tests/slopcc/limits_test.py`, in `make check`) pins both
columns, that stage 2's is never the shorter one, and `slopcc-ubsan-libc`'s two limits and
its build tags for both: it calls each suite's own function that starts a program with a
stand-in that only writes down the limit. Each of four wrong values planted in a copy (that
suite's two limits, one of its tags, stage 2's limit of `slopas-test`) fails it.

`SLOPB_TOOLS=DIR` gives 14i's build of `build/slop` other tools (default `build/bin`), for
example those of the `slopcc` package (D-253). `build/slop.tools` has their hashes, and other
tools make the build again.
`make slopcc-libc-stage2` remakes the `-O0` build of 14i–14k with stage 2's tools in
`build/slop-by-stage2` and compares it with `build/slop` the same way, so that every
suite and QEMU boot of 14i–14k would have run on stage 2's output.

Results, 2026-12-13, dev container, one suite at a time, **on the pre-merge head**
(`6234b1bd`: 14l at `6857a2b1`; the merge of 14l at `3652e93f` changed slopas, so these
are evidence for that head; the suites rerun after the merge are listed below the
tables). Local times; the runs that
start sloplibc test programs need `qemu-x86_64`, because Rosetta crashes them, so
those were run with `RUNNER=qemu-x86_64`; "neutral" is a local run in which the
`slopcc-ubsan` the suite compares with is replaced by stage 2's `slopcc` (a wrapper
used for this run only, not in the repository), to see what fails apart from the bug:

| Suite | Stage 2 | Time | Cause of each failure |
|---|---|---|---|
| `slopcc-test` | PASS (340 checks) | 6 s | |
| `slopcc-diff` | PASS (350 runs, 313 sources, 3,710,114 tokens) | 53 s | |
| `slopcc-fuzz` | PASS (12,000 inputs; 285 through the stage-2 binary equal) | 17 s | |
| `slopcc-parse-test` | PASS (400) | 18 s | |
| `slopcc-parse` | PASS | 89 s | |
| `slopcc-sema-test` | PASS (688) | 50 s | |
| `slopcc-sema` | PASS | 148 s | |
| `slopcc-sema-diff` | PASS | 42 s | |
| `slopcc-run-test` | FAIL, 3 of 392 checks; neutral PASS (43 s) | 43 s | bug: "slopcc-ubsan gives the same assembly" on `gnubuiltins`, `int128`, `variadic` |
| `slopcc-codegen-test` | PASS (281) | 9 s | |
| `slopcc-codegen-fuzz` | FAIL, every chunk; neutral PASS (10,000 programs, the 2 known GCC `-O2` disagreements; 981 s) | 137 s | bug: "slopcc and slopcc-ubsan give different assembly" (the run stopped when the scratch tmpfs was full: every failing chunk keeps its files) |
| `slopcc-codegen-sources` | FAIL; neutral PASS (78 s) | 65 s | bug: `slopcrypto/src/fe25519.c`, `slopsh/arith.c` "slopcc-ubsan differs" |
| `slopcc-float-consts` | PASS (100 units) | 31 s | |
| `slopcc-abi-matrix` | FAIL, 2 of 16 checks; neutral PASS (795 signatures; 26 s) | 24 s | bug: same assembly |
| `slopcc-libc-math` | FAIL, 6 of 65 under `qemu-x86_64`: the same 6 FAIL lines as stage 1's run there (14 s) | 19 s | environment: `access` ×4, `finit_module`, `getrlimit`, `close_range` under qemu-user; under Rosetta the programs crash (status −11) |
| `slopas-test` | PASS | 90 s | |
| `slopas-diff` | PASS | 127 s | |
| `slopas-fuzz` | PASS | 164 s | |
| `slopld-diff` | PASS | 113 s | |
| `slopld-test` | PASS (621 checks, 3 GNU-linked skips) | 29 s | |
| `sloparc-test` | PASS (133) | 6 s | |
| `slopcc-ubsan-test` | FAIL, 24 checks (1,441 trap runs right); neutral 6 of 4,103 (28 s) | 18 s | bug: same assembly, and the golden IR dumps `ir-arith`, `ir-memory`, `ir-object` (made by stage 1); neutral: only the golden dumps, for both binaries |
| `slopcc-ubsan-fuzz` | PASS (1,152 cases) | 26 s | |
| `slopcc-ubsan-sources` | FAIL, 283 of 354 runs; neutral PASS (149 s) | 117 s | bug: "slopcc-ubsan differs" |
| `slopcc-ubsan-libc` | FAIL, 58 of 396 under `qemu-x86_64` (stage 1 there: 1 of 396, 378 s); neutral 4 of 396 (468 s) | 392 s | bug: 57 "same assembly"; environment: the rest, in the debug-allocator runs (`getcwd`, `.err`/`.out` of the debug programs), which fail in GCC's own debug build too and vary from run to run under qemu-user here |
| `slopcc-opt-test` | FAIL, 1 of 1,151 under `qemu-x86_64`; neutral the same 1 (80 s) | 73 s | bug: the golden IR dump `fold_checks.ir` (made by stage 1) |
| `slopcc-codegen-fuzz-opt` | FAIL, every chunk; neutral PASS (10,000 programs; 636 s) | 320 s | bug: same assembly |
| `qemu-insn-count-test` | PASS (17 checks) | 19 s | |
| `slopcc-build-check-test` | PASS (76 cases) | 152 s | |
| `slopcc-libc-compare-test` | PASS (22 cases) | 41 s | |

The eleven `-O1` suites on stage 2 (`SLOPCC_OPT=-O1`, all under `qemu-x86_64` here):

| Suite at `-O1` | Stage 2 | Neutral | Cause of each failure |
|---|---|---|---|
| `slopcc-run-test` | FAIL (`gnubuiltins`, `int128`), 50 s | PASS, 51 s | bug: same assembly |
| `slopcc-abi-matrix` | PASS, 32 s | PASS, 38 s | |
| `slopcc-codegen-test` | PASS (281), 36 s | PASS, 37 s | |
| `slopcc-codegen-sources` | FAIL (`fe25519.c`, `arith.c`), 81 s | PASS, 105 s | bug: slopcc-ubsan differs |
| `slopcc-float-consts` | PASS, 53 s | PASS, 59 s | |
| `slopcc-codegen-fuzz` | FAIL (100 of 100 units), 266 s | PASS, 867 s | bug: same assembly |
| `slopcc-ubsan-test` | FAIL, 37 of 2,115, 888 s | FAIL, 32 of 4,103, 972 s | bug: 8 same assembly, 3 golden IR dumps; environment: 26 case programs meant to die of `SIGSEGV` time out after 30 s under qemu-user, GCC's UBSan build among them |
| `slopcc-ubsan-fuzz` | PASS (1,152), 155 s | PASS, 147 s | |
| `slopcc-ubsan-sources` | FAIL (`arith.c`), 147 s | PASS, 167 s | bug: slopcc-ubsan differs |
| `slopcc-libc-math` | FAIL, the same 6 of 65, 21 s | the same, 27 s | environment (as above) |
| `slopcc-ubsan-libc` | FAIL, 1 of 396, 361 s | FAIL, 1 of 396, 312 s | environment: a debug program's `.err` (as above); no "same assembly" failure at `-O1` |

No failure is a bug in 14m's own work: every one is either the bug below (its
differences disappear when the `slopcc-ubsan` they are compared with is stage 2's own
`slopcc`, apart from the golden IR dumps made by stage 1) or the environment (qemu-user
on this machine: the same failures in stage 1's or GCC's builds there; on CI the
programs run natively).

After the merge of 14l at `3652e93f` (merge `2b039c9e`), with every stage rebuilt,
one at a time: stage 1's `slopcc-build-check-test` (81 cases, 170 s) and
`slopcc-libc-compare-test` (36 cases, 69 s) PASS; on stage 2 (`SLOPCC_TOOLS`)
`slopas-test` (105 s), `slopas-diff` (133 s), `slopas-fuzz` (201 s),
`slopcc-libc-compare-test` (36 cases, 72 s), `slopcc-build-check-test` (81 cases,
175 s), `slopcc-test` (340, 7 s), `slopld-test` (621, 3 skips, 35 s) and `sloparc-test`
(133, 8 s) PASS; `slopcc-run-test` (48 s) fails as before, on the same three "same
assembly" checks (the bug). The other suites were not run again after the merge.

`slopcc-libc-stage2`: FAIL, 369 of the 1,092 files differ (369 s, mostly the stage-2
tools' build: 1,585 commands). All of them are UBSan objects or depend on two plain
ones: 168 UBSan `.s` and their 168 `.o`, 3 UBSan archives and 20 UBSan binaries; of the
plain build only `slopcrypto/src/fe25519` (`__int128`) and `slopsh/arith`
(`__builtin_mul_overflow`), their `.s` and `.o`, `libslopcrypto.a` and the five binaries
that link them. Every difference has the same size in both builds.

### Bug found: slopcc's output depended on the compiler that built it (fixed in #227)

slopcc's lowering passes several IR-emitting calls as arguments of one call, for
example `slopcc/lcheck.c:388`:

```c
chk_require(g, CC_EQ, ir_binop(g, IR_AND, IT_I64, p, ir_const(g, IT_I64, align - 1)),
            ir_const(g, IT_I64, 0));
```

C leaves the order in which a call's arguments are evaluated unspecified. GCC
evaluates these right to left, slopcc left to right, so the instructions are emitted
in a different order (here `const 0` first in stage 1's slopcc, `const 7` and `and`
first in stage 2's), and the vreg numbers and the assembly differ. Both outputs are
correct; they are not the same. Shown with `--dump-ir` on `slopuser/auth.c` (the
UBSan alignment check), `slopcrypto/src/fe25519.c` (the order of a `pair` of 64-bit
halves, `l128.c`) and `slopsh/arith.c` (`umulw` and `trunc`, `lbuiltin.c:243`). A
scan of slopcc's sources for calls with two or more IR-emitting arguments finds 29
candidate sites: `l128.c` lines 53, 318, 337, 387, 443, 448, 500, 507, 509, 511, 536,
579 and `lbuiltin.c` 54, 243, 244, 267, 269 (14f), `lcheck.c` 97, 103, 154, 159, 162,
163, 202, 207, 279, 388, 448 and `lmem.c` 454 (14k).

What it affects: stage 1 and stage 2 give different text for UBSan checks, `__int128`
arithmetic and the overflow builtins, so `slopcc-libc-stage2` fails, and so does
every stage-2 suite check that compares stage 2's text with stage 1's: `slopcc-ubsan`
"gives the same assembly" (`slopcc-run-test`, `slopcc-abi-matrix`,
`slopcc-codegen-sources`, `slopcc-codegen-fuzz`, `slopcc-ubsan-test`,
`slopcc-ubsan-sources`, `slopcc-ubsan-libc`, `slopcc-codegen-fuzz-opt`) and the golden
IR dumps (`ir-arith`, `ir-memory`, `ir-object` of `slopcc-ubsan-test`,
`fold_checks.ir` of `slopcc-opt-test`). It did not show in stage 2 = stage 3, although that comparison is one
of stage 1's output (the files of stage 2) with stage 2's (the files of stage 3): the
tools' and sloplibc's own sources, compiled without the UBSan options, contain none of
the affected constructs. So that comparison is as strong as one of the two compilers for
plain code, and blind to the constructs its sources do not use, which `slopcc-stage-ir`
and `slopcc-libc-stage2` cover. Neither the GCC-built tools' output nor any program's
behaviour is affected. §7's
handoff said slopcc's output depends only on its input; that holds for one slopcc
binary, not across the compilers that built it.

The follow-up preserves stage 1's existing dumps by emitting right-hand
operands first. Never pass two expressions that emit IR as arguments of
the same call: bind the earlier emission to a local first.

### Time

Local, dev container under Rosetta on an Apple machine, one target at a time:

- Stage builds, one at a time on the pre-merge head: stage 2 `-O0` 26 s, `-O1` 26 s;
  stage 3 `-O0` 36 s, `-O1` 28 s. After the merge of 14l (`3652e93f`), `make -j4
  slopcc-selfhost` from a changed slopas: 1 min 25 s for stage 1's slopas, the four
  stage trees, the audits and the comparisons.
- `slopcc-selfhost-compare-test` 14 s (trees built), `slopcc-libc-stage2` 4 min 47 s
  after the merge (both 1,585-command builds; it fails).
- `slopcc-stage2-suites`, from the table above: the 30 suites 2,438 s as they ran (the
  failing fuzz runs stop early), 3,738 s with the neutral runs' times in their place
  (what they take when they pass); the eleven `-O1` suites 2,090 s, 2,782 s neutral, of
  which about 780 s are the 26 qemu-user timeouts of `slopcc-ubsan-test`. So, once the
  bug is fixed, about 1 h 45 min here under Rosetta and qemu-user; the same suites on
  stage 1 were not timed for comparison.
- 2026-12-20, merged tree: `make -j4 slopcc-selfhost` with all GCC builds before it 2 min
  23 s; `make -j3 slopcc-libc-stage2` 5 min 46 s beside another suite. On stage 2's tools,
  three suites at a time: `slopcc-codegen-sources` 203 s, `slopld-diff` 115 s,
  `slopld-test` 82 s, `slopcc-diff` 76 s, `slopcc-run-test` 73 s, `slopcc-codegen-test` 32 s.

On CI's run 50022955417 (2026-12-17) `slopcc-selfhost` took 18 s, its compare test 6 s,
`slopcc-libc-stage2` 2 minutes, and the first 17 stage-2 suites 29 minutes one after the
other; the whole list was estimated at about an hour from that.

The single CI job with all 41 runs took 1 h 42 min in run 50571674080 (two suites
stopped at their limits) and 59 minutes in run 50576567369 (every suite passed; 14n's
branch, the same stage 2). The same suite took 1.3 to 2.8 times as long on the slower
runner, most 1.6 to 2. The three runs of the program fuzzers are about four fifths of
the work (49, 49 and 30 minutes there), and the suites already keep all four CPUs busy,
so more of them side by side would gain nothing. **The two jobs are estimated at 49 and
58 minutes on the slower runner and 28 and 36 on the faster one**, setup included: a
model that shares four CPUs among the running suites, with each suite's work taken from
the `suite-time:` lines; it gives 67 + 31 minutes for the plain and the `-O1` runs of
the first job, which took 66 + 31.

The two jobs' first run (50599417993 on `65354e8f`, 2026-12-20) passed, every suite:
`slopcc-stage2-suites` in 23 minutes and `slopcc-stage2-opt-suites` in 32, of 120 each. The
longest runs were the three of the program fuzzers (922, 766 and 961 s) and
`slopcc-ubsan-libc` (447 s, 336 s at `-O1`). The merge of 14l that followed changed none of
their work, only `slopcc-ubsan-libc`'s limits.

`make check` with 14m in it took 58 minutes there as the ordinary user and 76 as root; on
14l's `5ff749aa` (run 50568205153) it took 98 and 76. Runners differ more than that: the
`-O1` run of `slopcc-codegen-fuzz` took 10 min 40 s in one and 19 min in the other. Both
runs finished every target (`-k`), with `slopcc-libc-test` failing on 14i's old limit. What
14m adds cannot be read from that; from the single times above it is about 3 minutes of
one processor on a fast runner and, estimated, 5 to 6 on the slow one, where the job would
have about 15 to 20 of its 120 minutes left.

### Bugs found in earlier sub-items

One, above: the evaluation-order dependence in `l128.c` and `lbuiltin.c` (14f) and
`lcheck.c` and `lmem.c` (14k). Fixed in the #227 follow-up.

### Not done in 14m

- CI must confirm the branch after the merge of 14l at `d1a9a8b1`: on `65354e8f` both
  stage-2 jobs passed, and `make check` and `make run-tests` failed only on limits of 14i
  and 14j that this merge brings in raised.
- The owners' answers to D-152's numbered choices (among them whether the fixed
  point is the whole toolchain, both `-O` levels, and what "every slopcc test" means).
- The UBSan builds of the tools, the debug-allocator library and the fuzzers are not
  built with slopcc (D-152 choice 1 (c)).

## 20. The SPAM packages (14n)

**State (2026-12-20):** implemented on the branch `stage8-14n-slopcc-package`, stacked on
14m; D-219. A package builds from C source on Slopinux itself, with no GCC. The agent's
choices of D-219 await the owners.

| Package | Content | Made by |
|---|---|---|
| `slopcc-bootstrap` 0.1.0 | `bin/`: stage 2's slopcc, slopas, slopld and sloparc | the ordinary build; `spam package` signs it |
| `slopcc` 0.1.2 | `bin/`: the four tools and `cc` (§21); `lib/`: `libsloplibc.a`, `start.o`; `include/`: sloplibc's headers | `spam build` from source, with `slopcc-bootstrap` |
| `slophello` 0.1.0 | `bin/slophello` | `spam build` from source, with `slopcc` |

### Using the compiler in a recipe

Name it in `package.toml` (`[dependencies]` with `build = ["slopcc@>=0.1.2,<0.2.0"]`) and write full
paths in the script, as `spam/recipes/slophello/build.sh.in` does:

```sh
/deps/slopcc/bin/slopcc -c -I/deps/slopcc/include -o hello.o hello.c
/deps/slopcc/bin/slopld -static -o "$DESTDIR/bin/hello" hello.o \
    /deps/slopcc/lib/start.o /deps/slopcc/lib/libsloplibc.a
```

The lower limit is the first release whose C library has what the recipe needs. The upper one is there
because 0.2.0 will not have the library any more (D-261). The twelve recipes that D-277 names ask for
exactly this. `slopfetch` and `slophello` still ask for any `slopcc` and get the upper limit in step
3 of D-261.

### `make slopcc-packages`

Audits stage 2's four tools and `cc`, then writes `build/slopcc-packages/`
(`scripts/make-slopcc-packages.py`):

- `packages/NAME/` — `package.toml` and `payload/` of each of the three packages, as
  `spam package` takes them;
- `recipes/NAME/` — `package.toml`, `build.sh` and `sources/` of `slopcc` and
  `slophello`, as `spam build` takes them;
- `SHA256SUMS` of all of it.

Every invocation of the phony target verifies the tree after the `SHA256SUMS` rule, even
when `SHA256SUMS` already exists (`make-slopcc-packages.py --verify --sources ...`): the
expected paths, file and directory modes, every digest and the exact sorted
`SHA256SUMS` entries, with missing or unexpected files, directories, symlinks and
entries refused nonzero and named. `make slopcc-packages-test` (in `make check`;
`tests/slopcc/slopcc_packages_test.py`) builds a synthetic tree with the real script,
plants 14 defects and checks six of them through the make target itself (42 checks).

It signs nothing and reads no key. The output depends on the tree only. Even with
`SLOPB_OPT=-O1`, the package uses the ordinary unoptimized `slophello` to match
its recipe. The recipes'
fixed parts are in `spam/recipes/`; the version, the checksum of the source archive and the
lists of objects, in link order, are filled in. The versions are in
`make-slopcc-packages.py`, which writes packages and recipes with the functions of
`scripts/release.py` (D-241). How a key holder publishes the packages is in
[LIVE-REPO.md](../spam/LIVE-REPO.md).

### The test

`make run-test-slopcc-package` (in `make run-tests`) boots an image whose `/bin` holds
`spam`, slopsh and slopbox and no compiler. As an ordinary user it:

1. signs the three prepared trees with a test key, makes a repository and publishes only
   `slopcc-bootstrap` in it; `slophello` cannot be built yet. Each tool of the starting
   package first gets one zero byte after its end, so it runs as before but is not stage
   2's file: a recipe that copied it instead of compiling would fail step 4 (the agent's
   choice, D-219 choice 12, awaiting the owners). A recipe that only copies is built, and
   each of its four tools must differ from stage 2;
2. runs `spam build` on the `slopcc` recipe: 154 files compiled and assembled, the
   library and four programs, in the sandbox;
3. publishes the result in the same repository and runs `spam build --install` on the
   `slophello` recipe, which sees `slopcc` and not the starting package;
4. compares every entry of both built packages with the prepared trees, byte for byte;
5. runs the installed `slophello`, and checks that no compiler is in the profile; then
   installs `slopcc` and builds and runs a C program with its `cc` (§21);
6. changes one byte in each of the six files the owners named and requires the
   comparison to find it.

Results, 2026-12-20, dev container (QEMU under TCG, on an Apple machine): PASS, 49 checks,
96 s; `spam build slopcc` 74 s, `spam build slophello` 2.7 s, the copying recipe 2.4 s.
An image whose `slopcc` recipe copies the tools where it should link them fails and names
the four. Two other changed images failed the suite's first version (42 checks, 75 s) as
they must: with `-O1` in the recipe the four tools, the library and `slophello` differ;
with one byte of the expected `libsloplibc.a` changed that file differs.
`slopcc-libc-repro` requires two clean builds of `make slopcc-packages` to have the same
`SHA256SUMS`.
`slopcc-packages-test` passes (34 checks) on 2026-12-20, including four defects through
`make slopcc-packages` with its stamp rule suppressed.
The guest has QEMU's default 256 MiB of memory.

### Not done in 14n

- Publishing: a key holder does it (326.b). `slopcc` 0.1.0 and 0.1.1 are in the live
  `dev` repository ([LIVE-REPO.md](../spam/LIVE-REPO.md)); `slopcc-bootstrap` is not. 0.1.2, the
  version made here, is not published yet.
- `slopcc` does not link (`cc` does, §21), and recipes cannot find it by name (D-219, 322.a).

## 21. The command `cc`

`cc` turns C files into a program (issue #469, slopcc-001):

```sh
cc -o hello hello.c
```

```text
cc [-c] [-o output] [-I dir] [-D name[=value]] [-U name] [-O0|-O1] file.c|file.S|file.o|file.a...
```

| Option | Meaning |
|---|---|
| `-o output` | the program, or with `-c` the object; without it `a.out`, or with `-c` each file's base name with `.o` in the current directory |
| `-c` | stop after compiling; takes `.c` and `.S` files, and with `-o` only one |
| `-I`, `-D`, `-U`, `-O0`, `-O1` | given to `slopcc` unchanged, in order |

Every other option (`-l`, `-L`, `-O2`, `-g`, `-shared`, ...) and every other kind of file is
a usage error. `cc` compiles and links nothing itself (`slopcc/ccmain.c`); it runs the
tools of its own directory, where ROOT is the directory above that one, or another place
if that has no C library (below):

```sh
slopcc -c OPTIONS -I ROOT/include -o OBJECT file.c
slopcc -E -P OPTIONS -I ROOT/include -o TEXT file.S    # then: slopas -o OBJECT TEXT
slopld -static -o OUTPUT OBJECT... ROOT/lib/start.o ROOT/lib/libsloplibc.a
```

- **Where ROOT is:** the kernel's `/proc/self/exe` says, so links to `cc`, such as those of
  a SPAM profile, do not matter. The `slopcc` package has this layout. In the build tree
  `build/bin/cc` finds `build/include` (a link to `sloplibc/include`) and
  `build/lib/start.o`, which `make slopcc` puts there for it.
- **Without a C library in ROOT** (neither `lib/start.o` nor `lib/libsloplibc.a`) `cc` takes it
  from the first of two other places that has it: the SPAM profile, found as the directory above
  that of the last link `cc` was started through, and the package `sloplibc` beside its own, as in
  `/deps` of a build. The directory, its `lib/` and its `include/` must belong to root or to
  `cc`'s owner, and nobody else may write to them; `cc` does not check what is below. If it finds
  no library that it may use, a failed run ends with a note: no C library was found, or which
  directory was not used and why. This is for a later `slopcc` package that depends on
  `sloplibc` (D-261); the present one has the library itself.
- **Order:** the caller's `-I` directories are searched before the library's; the linker
  gets the files in the order of the command line, sloplibc last.
- **Intermediate files** are files in memory, as in `slopcc -c` (§15): nothing is left
  behind, even when `cc` is killed. The tools name them `/proc/self/fd/N`; after a failed
  link or assembly `cc` adds which file each one belongs to:

  ```text
  slopld: error: /proc/self/fd/3: undefined symbol nowhere
  cc: note: /proc/self/fd/3 is the object of calls.c
  ```
- **Exit status:** 0; the status of the first tool that fails, after which nothing more
  runs; 1 when `cc` itself fails (a tool is missing or killed, the output is an input
  file, two `-c` objects have one name); 2 for a usage error. A failed link leaves an
  earlier output as it was. With `-c`, objects made before the failure stay.
- **Not for** Slopinux's own builds and recipes, which keep their explicit paths (§1 item
  16). `slopcc` is unchanged and still has no default include directories.

`cc` is built with the four tools, by slopcc too: stages 2 and 3 hold it (§19). The package
`slopcc-bootstrap` does not. Tests: `make slopcc-cc-test` and `make
run-test-slopcc-package` ([TESTING.md](TESTING.md)).
