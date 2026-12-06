# slopcc — the Slopinux C compiler

Stage 8 work item #14 (D-064, D-095). `slopcc` is an original C compiler, so that
packages can be built from source on Slopinux itself. It is written from the C17
standard (ISO/IEC 9899:2018), the x86-64 System V ABI and the ELF specification. No
code from GCC, Clang, TCC, chibicc, lcc, 8cc, cproc, QBE or any other compiler,
assembler or linker is pasted, ported or transliterated (AGENTS.md §3).

**State (2026-12-06):** sub-item 14a — the lexer and the preprocessor (`slopcc -E`).
Nothing compiles yet: without `-E`, `slopcc` refuses with exit status 2. The
measurable criteria and the plan below are **proposed and await the owner's
confirmation** (ROADMAP.md Stage 8 criterion 12).

## 1. Owner decisions (2026-12-06, D-095)

1. Language: a C subset large enough for Slopinux's own C code, not a new language.
2. Stage 8 counts the compiler as done when it builds sloplibc, slopbox and slopsh,
   the results pass their existing test suites, and it builds itself (self-hosting).
3. Written in C, so that it can compile itself.
4. Parts: preprocessor, compiler, assembler and static linker, all original.
5. Basic optimisation is required.
6. Delivered as a SPAM package (a build dependency that recipes declare), not part of
   the base image.
7. Work starts now, in parallel with the remaining SPAM work.

## 2. Plan

One pull request per sub-item, each with its own acceptance test. The criteria they
add up to are ROADMAP.md Stage 8 criterion 12 (proposed).

| # | Sub-item | Acceptance test |
|---|---|---|
| 14a | Criteria and plan; component; lexer and preprocessor (`slopcc -E`) | `slopcc-test` (directive and macro cases, every C17 6.10.3.5 example), `slopcc-diff` (token-identical to `gcc -E` on every C source of sloplibc, slopbox, slopsh, slopcc), `slopcc-fuzz` (12,000 generated inputs, UBSan build) |
| 14b | Parser: declarations, declarators, types, statements, expressions, initializers → syntax tree | every C source of sloplibc, slopbox, slopsh and slopcc parses; a syntax-tree dump of hand-written cases matches exactly; malformed cases give FILE:LINE diagnostics; ≥ 10,000 generated inputs without crash or hang |
| 14c | Semantic analysis: scopes, types, conversions, integer constant expressions, `sizeof`/`_Alignof`/`offsetof`, struct and union layout of the x86-64 SysV ABI, `_Static_assert` | `slopcc -fsyntax-only` accepts every C source above; size, alignment and member offsets of every struct and union in Slopinux's headers equal GCC's (generated probes); every constraint violation of a case list is diagnosed |
| 14d | Code generation for integer and pointer code (x86-64, AT&T assembly text) and the SysV calling convention for scalars | a run-test corpus (`tests/slopcc/run/`) compiled by slopcc, assembled and linked by the GNU tools against sloplibc, gives the same output and exit status as the GCC build; calls between slopcc- and GCC-compiled functions in both directions |
| 14e | `float`, `double`, `long double` (x87), conversions, the floating-point builtins sloplibc uses | the run-test corpus with floating point; libc-test's float, math and printf-float parts pass with sloplibc's maths compiled by slopcc |
| 14f | Variadic functions, structures passed and returned by value, the rest of the ABI and the GCC constructs the owner decides to support (question 3) | an ABI matrix (every argument class, by value and variadic) against GCC in both directions |
| 14g | Assembler (`slopcc -c`, ELF64 relocatable objects) for everything slopcc emits and for sloplibc's `.S` files (question 4) | for the run-test corpus and sloplibc's sources, objects from the slopcc assembler and from GNU `as` have the same section contents, symbols and relocations; ≥ 10,000 generated assembler inputs |
| 14h | Static linker and archiver (static ET_EXEC, no `PT_INTERP`, `.a` archives) | programs linked by slopcc pass the ELF audit (ARCHITECTURE.md §4.1) and run like the GNU-linked ones; ≥ 10,000 generated object/archive inputs |
| 14i | Building sloplibc with slopcc only | libc-test passes (normal and debug-allocator builds) with sloplibc and the test built, assembled and linked by slopcc, on the host and in QEMU |
| 14j | Building slopbox and slopsh with slopcc only | `slopbox-test` and `slopsh-test` pass with slopcc-built binaries, and the QEMU suites that boot them |
| 14k | Basic optimisation (question 1) | as the owner defines it; proposal in ROADMAP.md criterion 12 |
| 14l | Self-hosting | stage 1 = slopcc built by GCC; stage 2 = built by stage 1; stage 3 = built by stage 2; stage 2 and stage 3 are byte-identical and stage 2 passes every slopcc test |
| 14m | SPAM package | a `slopcc` package (compiler, headers, sloplibc archive) built by `spam build`; a test recipe that declares it as a build dependency builds and runs a C program in QEMU (needs SPAM work item 11) |

Optimisation (14k) comes before self-hosting so that the fixed point of 14l includes the
optimiser. The UBSan trap builds of the existing suites rely on GCC's sanitizer and are
not part of 14i/14j (question 6).

## 3. Design

### Pipeline

```
file.c ─► preprocessor ─► parser ─► semantic analysis ─► IR ─► optimiser ─► x86-64 code
          (14a, done)      (14b)        (14c)           (14d)    (14k)       (14d-14f)
                                                                               │ AT&T text
                                       static linker ◄── ELF64 .o ◄── assembler ◄┘
                                          (14h)                       (14g)
```

- **One binary, `slopcc`,** with the usual driver options (`-E`, `-S`, `-c`, `-o`,
  linking when none is given). The preprocessor keeps the whole translation unit in one
  arena and hands the parser a stream of tokens (`pp_next()`), so the compiler does not
  re-lex text.
- **Syntax tree, then IR.** The parser builds a typed syntax tree; semantic analysis
  annotates it. Code generation lowers each function to a small three-address IR on
  virtual registers, grouped in basic blocks (a control-flow graph). The optimiser works
  on that IR; the back end allocates registers (linear scan over the SysV registers is
  the planned allocator) and writes AT&T assembly text.
- **Assembly text between compiler and assembler.** It keeps 14d-14f testable with GNU
  `as` before 14g exists, lets the assembler be tested against GNU `as` on identical
  input, and matches the syntax of sloplibc's two `.S` files.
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
it includes contain `__attribute__((format, noreturn))`, which slopcc will have to
accept anyway to compile sloplibc. It is compiled like every C component (Makefile
CFLAGS, static, ELF-audited, `-fanalyzer` clean, part of `repro-check`).

### Files

| File | Contents |
|---|---|
| `slopcc/main.c` | command line, output |
| `slopcc/arena.c`, `arena.h` | the capped arena every allocation comes from |
| `slopcc/pp.h` | preprocessor data structures and interfaces |
| `slopcc/source.c` | phases 1-2: reading files, trigraphs, line splices, line numbers |
| `slopcc/lex.c` | phase 3: preprocessing tokens, identifier table |
| `slopcc/directive.c` | phase 4: directives, conditional inclusion, `#include`, token source, public entry points |
| `slopcc/macro.c` | macro definitions and replacement |
| `slopcc/ppexpr.c` | `#if` expressions |
| `slopcc/ppout.c` | the `-E` text writer |
| `slopcc/diag.c` | diagnostics, allocation helpers |
| `tests/slopcc/` | case runner, cases, differential test, fuzz driver |

## 4. The preprocessor (14a)

```
slopcc -E [-P] [-I dir] [-D name[=value]] [-U name] [-o out] file.c
```

`-E` is required. `-P` drops the `#line` markers. `-I` adds search directories in
order; there are **no default include directories**. `-D name`, `-D name=value` and
`-D 'name(params)=value'` define and `-U name` undefines, in command-line order after
the predefined macros. Any other option, a second input, standard input (`-`) and a
missing option value end with exit status 2. Errors in the input give one line per
diagnostic, `FILE:LINE: error: MESSAGE` (the presumed location after `#line`), exit
status 1 and **no output at all** (nothing on standard output, no `-o` file).

### Supported language (C17 5.1.1.2 phases 1-4, 6.4, 6.10)

- **Phase 1-2:** trigraphs are replaced (C17 still has them; `gcc -std=c17` does the
  same). Backslash-new-line is deleted anywhere. CR LF is read as a new-line. A
  non-empty file without a final new-line gets one. Refused: NUL bytes, a CR not
  followed by LF, a file ending in backslash-new-line.
- **Phase 3:** all preprocessing tokens of 6.4: header names (in `#include` only),
  identifiers (ASCII; no universal character names, no `$`), pp-numbers, character
  constants and string literals with every prefix (`L`, `u`, `U`, `u8`), all
  punctuators including digraphs, and the single printable "other" characters
  (`@ $ \` \`). Comments are white space. Non-ASCII bytes are accepted only inside
  comments and literals. An unterminated comment is fatal; an unterminated literal
  is an error (in a skipped group or `#error` it is tolerated).
- **Directives:** `#if #ifdef #ifndef #elif #else #endif #include #define #undef #line
  #error #pragma`, the null directive, and digraph `%:` spelling. Anything else
  (`#warning`, `#include_next`, `#ident`, `# 12 "f"` line markers, …) is an error in
  a processed group and ignored in a skipped one. Extra tokens after `#else`,
  `#endif`, `#ifdef`, `#ifndef`, `#undef`, `#include` and `#line` are errors.
- **Macros:** object-like and function-like, `#`, `##`, placemarkers, variadic
  macros with `__VA_ARGS__`, rescanning, the no-recursion rule, redefinition only
  when identical (6.10.3p2). C17 constraints are errors: missing white space after an
  object-like macro name, `#` not followed by a parameter, `##` at either end,
  `__VA_ARGS__` outside a variadic macro, a variadic macro invoked without an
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
- **`#pragma` and `_Pragma`** are passed on unchanged as `#pragma` lines (the
  compiler will ignore those it does not know); pragma tokens are not macro-replaced.
- **Predefined macros:** `__FILE__`, `__LINE__` (the line of the macro name for a
  multi-line invocation), `__STDC__` 1, `__STDC_VERSION__` 201710L,
  `__STDC_HOSTED__` 0, `__DATE__` "Jan  1 1970" and `__TIME__` "00:00:00" (fixed so
  that output is reproducible; C17 6.10.8.1 allows a fixed date when the date is not
  available), the target identity `__x86_64__`, `__x86_64`, `__LP64__`, `_LP64`,
  `__CHAR_BIT__`, and the macros sloplibc's `stdint.h`, `stddef.h` and `math.h` use
  (`__INTn_TYPE__`, `__UINTn_TYPE__`, `__INTn_MAX__`, `__UINTn_MAX__`, `__INTn_C`,
  `__UINTn_C`, the `INTPTR`, `UINTPTR`, `INTMAX`, `UINTMAX`, `SIZE` and `PTRDIFF`
  variants, `__SIZE_MAX__`, `__LONG_MAX__`) with GCC's values for x86-64 Linux.
  `__GNUC__`, `__linux__` and the other GCC macros are **not** defined. Only the
  standard macros (`defined`, `__FILE__`, `__LINE__`, `__DATE__`, `__TIME__`,
  `__STDC__`, `__STDC_VERSION__`, `__STDC_HOSTED__`) are protected from `#define`
  and `#undef`.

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
example `+` `+`, `.` `.` `.`, `L` `"s"`, `/` `/`).

### `-E` output

Tokens keep the line they came from (the macro name's line for a replacement). With
markers, a jump of up to 8 lines is written as empty lines, anything else as
`#line N "FILE"`; with `-P` each source line that produced tokens is one output line.
Tokens are separated by one space where the source had white space or where they
would otherwise paste together; `#pragma` lines are written as such.

### Memory and limits

Everything of a translation unit is allocated from one arena with a **256 MiB cap**;
reaching it is a fatal error, never a crash. Further limits (each a fatal error with
FILE:LINE): source file 16 MiB, `#include` depth 64, 4096 `#include`s executed,
`#if` nesting 256, 256 macro parameters, argument pre-expansion nesting 256 (this
bounds the C stack), `#if` expression nesting 256, 4,000,000 macro expansions, and 20
errors. `#include` refuses anything that is not a regular file (a FIFO or device can
neither hang nor flood it); files are opened with `O_NONBLOCK|O_NOCTTY|O_CLOEXEC`.

## 5. Tests

| Target | What |
|---|---|
| `slopcc-test` | `tests/slopcc/test_slopcc.py`: every `tests/slopcc/cases/*.c.in` with exact expected output (`.out`), expected tokens (`.tok`, used for the standard's examples) or exact diagnostics and status 1 (`.err`), plus generated cases (usage errors, `-o`, phase 1-2 bytes, every limit, FIFO and directory includes); all run on `slopcc` and on its UBSan trap build `slopcc-ubsan` |
| `slopcc-diff` | `tests/slopcc/diff_gcc.py`: every C source of sloplibc (and `stdlib.c` with `-DSLOP_MALLOC_DEBUG=1`), slopbox, slopsh and slopcc — and, beyond what 14a requires, slophello, slopinit, sloplog, slopcrypto, slopuser and slopnet with their test `-D` variants — preprocessed by `$(CC) -E` and `slopcc -E` with the Makefile's include paths and options, compared as token sequences (white space and line markers ignored); the first difference is printed |
| `slopcc-fuzz` | `build/bin/slopcc-pp-fuzz` (UBSan traps, preprocessor in-process): every input file first preprocesses without error; then 12,000 generated inputs (token soup with directives, macro definitions, broken literals and comments, splices, trigraphs, stray bytes, exponential expansions, deep nesting; and real sources with random mutations) under an 8 MiB arena; checks the cap is never exceeded and that every 97th input gives the same result when run again; a hang fails by `timeout 600` |

**Naming rule for test inputs.** A C file that is test data (a case, a parser or
code-generator input, deliberately invalid code) is named `NAME.c.in`, never `NAME.c`:
`make analyze` (`scripts/analyze.sh`) compiles every `*.c` in the tree with the project's
warnings as a program source. Headers included by cases keep `.h` (nothing discovers
`*.h`, and C17 6.10.3.5 example 4 builds the name `vers2.h`); real programs such as
`tests/slopcc/pp-fuzz.c` keep `.c` and are analysed. `slopcc-test` fails on a `*.c` under
`tests/slopcc/cases/`.

The C17 examples typed in from the standard: 6.10.3.3 (`hash_hash`), 6.10.3.4 (`f(2)(9)`),
6.10.3.5 examples 1-7 (example 4 with its `#include`), and 6.10.9 (`_Pragma` from a
macro).

On the arm64 Mac of D-070, `slopcc` cannot run under Rosetta: the three targets run in
the x86-64 test VM (see the handoff below) or in CI.

### Differential test exceptions

None: on 2026-12-06 all 168 preprocessing runs (648,051 tokens) were identical to
`gcc -E` (GCC 16.2.1). An exception would go into `EXCEPTIONS` in `tests/slopcc/diff_gcc.py` with its reason and
be listed here.

### Mutation check

Deliberate bugs in isolated copies outside the repository made `slopcc-test` fail
(2026-12-06, test VM): letting a macro expand inside its own replacement (hide-set
check removed in `expand_next`: 10 of 172 checks fail) and breaking `##` (the pasted
token keeps only the left operand: 16 of 172 fail). `slopcc-diff` passed with both
mutants: Slopinux's sources do not exercise those rules, so the case suite, not the
differential test, is what guards them.

## 6. Handoff (for the next sub-item)

- **Where things are:** sections 3 and 4; `slopcc/pp.h` documents the preprocessor's
  interface. The parser (14b) should consume `pp_next()` (fully replaced tokens,
  `TK_PRAGMA` for pragmas, `TK_EOF` at the end; `struct tok` has spelling, kind,
  punctuator code, file and line) instead of the `-E` text.
- **Next step:** 14b, the parser. Start from the sources it must parse (sloplibc,
  slopbox, slopsh, slopcc); `slopcc-diff`'s file list is the corpus. Keep the source
  rules of section 3 for the compiler's own code.
- **Test inputs:** name C test data `NAME.c.in` (section 5, naming rule); only real
  test programs are `*.c`.
- **Build and test on the owner's Mac:** build in the `slopinux-dev:issues` container
  (`make -j4 slopcc`); run `slopcc` only in the x86-64 test VM (QEMU TCG in the
  container, the repository over 9p; see docs/DEPENDENCIES.md D-070 and the
  `experiments/rust-rewrite` branch's `scripts/dev-container/vm-run.sh`), e.g.
  `BUILD=$PWD/build python3 tests/slopcc/test_slopcc.py`. Do not run `make check` or
  `make run-tests` locally; CI runs them on every pull request.
- **Open owner questions:** ROADMAP.md criterion 12 is a proposal. The questions are
  listed in STATUS.md (*Next tasks*) and in the PR of 14a: the meaning and measure of
  "basic optimisation", which C code beyond the three named components is in scope,
  how GCC extensions in the sources are handled, how the `.S` files are handled, the
  command names, and the UBSan builds.
