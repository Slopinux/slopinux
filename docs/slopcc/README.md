# slopcc — the Slopinux C compiler

Stage 8 work item #14 (D-064, D-095). `slopcc` is an original C compiler, so that
packages can be built from source on Slopinux itself. It is written from the C17
standard (ISO/IEC 9899:2018), the x86-64 System V ABI and the ELF specification. No
code from GCC, Clang, TCC, chibicc, lcc, 8cc, cproc, QBE or any other compiler,
assembler or linker is pasted, ported or transliterated (AGENTS.md §3).

**State (2026-12-06):** sub-item 14a — the lexer and the preprocessor (`slopcc -E`).
Nothing compiles yet: without `-E`, `slopcc` refuses with exit status 2. The owner
answered the compiler questions on 2026-12-06 (§1). ROADMAP.md Stage 8 criterion 12 and
the plan below follow those answers; the parts of the wording the agents added to make
the criteria testable are marked *proposed* and await the owner's confirmation (§7).
The compiler work was paused on 2026-12-07 and resumed on 2026-12-12 with the second
review round of 14a (the `-E` spelling of literals in which a line splice leaves a
trigraph, and the reserved uses of `__VA_ARGS__`; §4, §5, D-095).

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
    The archiver is its own command too; its name (`slopar`) is the agents' proposal.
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

## 2. Plan

One pull request per sub-item, each with its own acceptance test. The criteria they
add up to are ROADMAP.md Stage 8 criterion 12. The order and the acceptance tests are
the agents' plan (*proposed*, §7); the scope they implement is the owner's (§1).

| # | Sub-item | Acceptance test |
|---|---|---|
| 14a | Criteria and plan; component; lexer and preprocessor (`slopcc -E`) | `slopcc-test` (a case for every rule of C17 6.10, table in §5; every C17 6.10.3.5 example), `slopcc-diff` (token-identical to `gcc -E` with the real build's options on every C source an audited binary compiles), `slopcc-fuzz` (12,000 generated inputs, UBSan build, -E output read back, a sample through the binary) |
| 14b | Parser: declarations, declarators, types, statements, expressions, initializers, the GCC syntax the sources use (`__attribute__`, `__asm__`, `__int128`, `__builtin_*` calls) → syntax tree | every C source of every component (the `slopcc-diff` set) parses; a syntax-tree dump of hand-written cases matches exactly; malformed cases give FILE:LINE diagnostics; ≥ 10,000 generated inputs without crash or hang |
| 14c | Semantic analysis: scopes, types, conversions, integer constant expressions, `sizeof`/`_Alignof`/`offsetof`, struct and union layout of the x86-64 SysV ABI, `_Static_assert`, `__int128`, the attributes the sources use | `slopcc -fsyntax-only` accepts every C source above; size, alignment and member offsets of every struct and union in Slopinux's headers equal GCC's (generated probes); every constraint violation of a case list is diagnosed. *Proposed:* from 14c `slopcc` defines `__STDC_NO_VLA__`, `__STDC_NO_ATOMICS__` and `__STDC_NO_THREADS__` (C17 6.10.8.3): variable length arrays, `_Atomic` and `<threads.h>` are not supported and no Slopinux source uses them |
| 14d | Code generation for integer and pointer code (x86-64, AT&T assembly text) and the SysV calling convention for scalars | a run-test corpus (`tests/slopcc/run/`) compiled by slopcc, assembled and linked by the GNU tools against sloplibc, gives the same output and exit status as the GCC build; calls between slopcc- and GCC-compiled functions in both directions |
| 14e | `float`, `double`, `long double` (x87), conversions, the floating-point builtins sloplibc uses | the run-test corpus with floating point; libc-test's float, math and printf-float parts pass with sloplibc's maths compiled by slopcc. *Proposed:* complex types are not supported (no source uses them) and `__STDC_NO_COMPLEX__` is defined from 14e |
| 14f | Variadic functions, structures passed and returned by value, the rest of the ABI, `__int128` arithmetic, every `__builtin_*` function and the `__asm__` subset the sources use | an ABI matrix (every argument class, by value and variadic) against GCC in both directions; each builtin and each `__asm__` use of the sources in a run test |
| 14g | Assembler **`slopas`** (its own command; ELF64 relocatable objects) for everything slopcc emits and for sloplibc's four `.S` files as they are (preprocessed by `slopcc -E` first) | for the run-test corpus and sloplibc's sources, objects from `slopas` and from GNU `as` have the same section contents, symbols and relocations; ≥ 10,000 generated assembler inputs |
| 14h | Static linker **`slopld`** (static `ET_EXEC`, no `PT_INTERP`) and the archiver (its own command; *proposed name* **`slopar`**; `.a` archives) | programs linked by `slopld` pass the ELF audit (ARCHITECTURE.md §4.1) and run like the GNU-linked ones; archives from the archiver are read by GNU `ld` and by `slopld`; ≥ 10,000 generated object/archive inputs |
| 14i | Building sloplibc's C library `libsloplibc.a` (and `start.o`) with slopcc, slopas and the archiver only | libc-test passes (normal and debug-allocator builds) with sloplibc and the test built, assembled and linked by slopcc's tools, on the host and in QEMU |
| 14j | Building every other C component and the C test programs with slopcc only: slopbox, slopsh, slopinit, sloplog, slopcrypto, slopuser, slopnet, slophello | each component's suite passes with the slopcc-built binaries (`slopbox-test`, `slopsh-test`, the slopinit, sloplog, slopcrypto, slopuser and slopnet suites, `slophello-test`), and the QEMU suites that boot them |
| 14k | Trap-on-undefined-behaviour instrumentation in slopcc (the checks the project's `UBSAN_FLAGS` ask GCC for: `-fsanitize=undefined,float-cast-overflow -fsanitize-trap=all`), so that the UBSan trap builds are built with slopcc | a case program per check (signed overflow, shifts, division, conversions, out-of-bounds indexes of arrays of known size, null and misaligned pointers, `__builtin_unreachable`, return from a value-returning function without a value, float-to-integer overflow, …) traps with the instrumentation and runs without it; `ubsan-trap-run` and every UBSan suite of `make check` (libc-test, slopbox, slopsh, sloplog, slopuser, slopcrypto, slopnet, slopinit UBSan builds) and the UBSan QEMU suites pass with the slopcc-built UBSan binaries |
| 14l | Basic optimisation: constant folding and propagation, dead-code elimination, register allocation, and the measured gain (§1 item 8) | a test per transformation showing it on IR and on emitted code; the gain measured as in ROADMAP criterion 12.6 |
| 14m | Self-hosting | stage 1 = slopcc built by GCC; stage 2 = built by stage 1; stage 3 = built by stage 2; stage 2 and stage 3 (and the `libsloplibc.a` each links) are byte-identical and stage 2 passes every slopcc test |
| 14n | SPAM package | a `slopcc` package (`slopcc`, `slopas`, `slopld`, the archiver, sloplibc's headers, `libsloplibc.a`, `start.o`) built by `spam build`; a test recipe that declares it as a build dependency builds and runs a C program in QEMU (needs SPAM work item 11) |

Instrumentation (14k) comes after the components build (14i, 14j) because it needs the
whole code generator and is tested on their suites; optimisation (14l) comes after it so
that the instrumented builds are also tested with the optimiser, and before
self-hosting so that the fixed point of 14m includes the optimiser.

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
  is a command too (*proposed name* `slopar`). When asked to assemble (`-c`) or link,
  `slopcc` does what users of other C compilers expect: it writes the assembly text
  and invokes `slopas`, then `slopld` with sloplibc's `start.o` and `libsloplibc.a`.
  Whether these are separate binaries or one multi-call binary installed under several
  names (like slopbox) is an implementation choice of 14g/14h, not decided now. The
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
  and C17 can be read as forbidding it, D-095; table in §5), a variadic macro invoked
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
- **`#pragma` and `_Pragma`** are passed on unchanged as `#pragma` lines (the
  compiler will ignore those it does not know); pragma tokens are not macro-replaced.
  The operand of `_Pragma` is, however: `_Pragma(STR)` with `#define STR "x"` gives
  `#pragma x`, because the operator is recognised after macro replacement of its
  operand (C17 6.10.9 does not say; GCC 16.2.1 gives the same result with `-E` and
  when compiling — checked 2026-12-06, contrary to the review's expectation that it
  refuses it). Destringizing turns `\\` into `\` and `\"` into `"` and drops an `L`
  prefix (case `pragma-destringize`).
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
  none of the conditional feature macros of 6.10.8.3 are defined in 14a; the
  sub-item that decides a feature defines its macro (*proposed*: `__STDC_NO_VLA__`,
  `__STDC_NO_ATOMICS__` and `__STDC_NO_THREADS__` from 14c, `__STDC_NO_COMPLEX__` from
  14e; `__STDC_IEC_559__` stays undefined, as with GCC for this target). `__DATE__`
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

White space between the two keeps them apart (`G(a) $N`), except around an empty argument or
macro inside another macro, which slopcc does not see: with `#define PAIR(x, y) x y`,
`PAIR(a,)$N` is an error too. GCC accepts the rows "`a$b` …", "the same …" and "`$ ## x`"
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
`"#"` — and in a `#pragma` body outside a literal a space separates such `?` tokens;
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

Each limit has a test (§5), with two that the `slopcc` binary cannot reach:
- **4,000,000 macro expansions:** every expansion allocates at least a token (64
  bytes) and a hide-set node (16 bytes), so the 256 MiB arena stops any input after
  about 3.3 million expansions. The limit guards the library interface (a larger
  arena); `slopcc-fuzz` reaches it in-process with a 1 GiB arena.
- **"macro replacement list too long"** (more than 2^28 tokens in one `#define`) is an
  overflow guard for the size computation: a 16 MiB file holds at most about 16.7
  million tokens, so no input reaches it, and it has no test.

## 5. Tests

| Target | What |
|---|---|
| `slopcc-test` | `tests/slopcc/test_slopcc.py`: every `tests/slopcc/cases/*.c.in` and `*.S` with exact expected output (`.out`), expected tokens (`.tok`, used for the standard's examples) or exact diagnostics and status 1 (`.err`); the output of every accepted case is read back (`slopcc -E` of its `-E` output must give the same tokens); the lines of every accepted `*.S` case must be those of `$(CC) -E -P` (indentation, repeated spaces and empty lines ignored), which shows a space after `$`; the `-E` output of `trigraph-splice` and of `trigraph-file-name` (every trigraph a splice can leave in a `#line` file name and `__FILE__`) preprocessed again by `slopcc -E` and by `$(CC) -E` with the build's `CFLAGS` (minus `-MMD -MP`) must keep the value of every literal and the `#line` file names (escape sequences decoded); plus generated cases: usage errors (also a new-line in a `-D` value), `-o`, the file names that are and are not assembly source, the spacing of tokens of 1 to 5,000 bytes, phase 1-2 bytes (NUL, lone CR, CR LF, backslash-new-line and backslash at end of file), the limits (16 MiB file, `#include` depth 64, 4096 `#include`s, `#if` depth 256, 256 macro parameters, argument nesting 256, expression depth 256, runaway expansion against the 256 MiB arena, 20 errors; the two exceptions of §4 "Memory and limits"), FIFO and directory includes; all run on `slopcc` and on its UBSan trap build `slopcc-ubsan` |
| `slopcc-diff` | `tests/slopcc/diff_gcc.py`: the runs are the real build's compile commands (`make -n -B` of every ELF-audit stamp, which executes nothing): every C and assembly (`.S`) source an audited binary compiles — every component, every variant (`-DSLOP_MALLOC_DEBUG=1`, `-DSLOPLOG_TEST`, …), every test program — preprocessed by `$(CC) -E` with that command's options (minus the ones that write files, so GCC gets the build's predefined macros: `-O2`, `-fno-pie`, …) and by `slopcc -E` with its `-I`/`-D`/`-U` options; compared as token sequences (white space and line markers ignored), the first difference printed. Commands whose options give GCC the same predefined macros (`-dM`) run once. For a `.S` file, the `slopcc -E -P` text and the file itself, both assembled by `$(CC) -c`, must also give byte-identical objects. It fails if a C or `.S` source under a component directory is compiled by no audited binary (except the five listed in `NOT_BUILT` with their reasons: the two files of the toolchain probe and three deliberately non-conforming ELF-audit fixtures; and the case inputs of `slopcc-test`), if a required component has no run, or if there are fewer than `MIN_RUNS` runs (224 on 2026-12-06, after `main` added `sloplibc/src/at.c`) |
| `slopcc-fuzz` | `build/bin/slopcc-pp-fuzz` (UBSan traps, preprocessor in-process): interface checks first (the input-nesting limit of `pp_push_file`, `pp_push_buffer` and `pp_push_command_line` gives a diagnostic; the expansion limit is reached with a 1 GiB arena); every input file preprocesses without error; then 12,000 generated inputs (token soup with directives, macro definitions, broken literals and comments, splices, trigraphs, splices that leave a trigraph in a literal, stray bytes, universal character names, `$`, exponential expansions, deep nesting, half of it as assembly source; and real sources, sloplibc's `.S` files among them, with random mutations) under an 8 MiB arena. Checked for each input: `pp_write_text()` fails exactly when errors were reported; every diagnostic is `FILE:LINE: error: ...` and their number equals the error count; under 30 s per input; the `-E` output reads back as the same token sequence (a `\?` the writer puts into a literal counts as `?`; every accepted token-soup input, every 4th accepted mutated source; those few whose output must start a line with a `#` from macro replacement, §4, are counted instead); every 97th input gives the same result again; every 40th input also goes through the real `slopcc` binary, which must give the same output and status 0, or status 1, no output and the same diagnostics (inputs that only the 8 MiB limit rejects are skipped). A hang fails by `timeout 600` |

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

On the arm64 Mac of D-070, `slopcc`, `slopcc-ubsan` and `slopcc-pp-fuzz` ran directly in
the x86-64 `slopinux-dev:latest` container on 2026-12-12, and so did the three targets
(earlier sessions used the x86-64 test VM, see the handoff below); CI runs them too.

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
| 6.10.3 p5-p6 | `__VA_ARGS__` only in the replacement list of a variadic macro (table below); unique parameters | `define-errors`, `va-args-reserved`, `va-args-cmdline`, `va-args-line`, `va-args-error`, `va-args-skipped` |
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
| 6.10.6 | `#pragma` (and `#pragma once` refused) | `pragma`, `pragma-bad`, `pragma-once` |
| 6.10.7 | null directive | `if-basic` |
| 6.10.8.1 | mandatory predefined macros, `__LINE__` across lines | `builtin`, `line-multiline`, `predefined` |
| 6.10.8 p2 | predefined macros cannot be defined or undefined | `define-errors` |
| 6.10.8.2, 6.10.8.3 | environment and feature macros: none defined in 14a (§4) | `predefined` (`__STDC_IEC_559__` stays an identifier) |
| 6.10.9 | `_Pragma`, destringizing | `pragma`, `pragma-bad`, `pragma-destringize`, `std-6.10.9-pragma` |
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
| `#pragma` and `_Pragma` operands, `#include`, `#line` | error | warning | `va-args-reserved`, `va-args-line` |
| the result of `##` (`__VA_ ## ARGS__`) | error (*the agent's choice, awaiting the owners*: the identifier does not occur in the source text; GCC warns too) | warning | `va-args-reserved` |
| `#error` text | not diagnosed (*the agent's choice, awaiting the owners*: tolerated like other text in `#error`, and the `#error` is an error anyway; the alternative is to refuse it, as C17 6.10.3p5 can be read) | warning (an error with `-Werror` or `-pedantic-errors`) | `va-args-error` |
| skipped groups, an `#elif` that is not evaluated | not diagnosed | not diagnosed | `va-args-skipped` |
| the replacement list of a variadic macro | allowed | allowed | `va-args-skipped`, `variadic` |

### Differential test exceptions

None: on 2026-12-13 all 274 preprocessing runs of the build's compile commands (237
sources, 3,021,952 tokens; this branch after merging `main` at `4ab90c0`, with the D-121
allocator, the SPAM sandbox code and sloptls) were identical to `gcc -E` (GCC 16.2.1);
on 2026-12-12 there were 260 runs and on 2026-12-06 224; on 2026-12-19, with the `.S`
files (D-214) and `main` merged, 323 runs of 282 sources (3,282,125 tokens). The literals of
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

For assembly source (2026-12-19, copies under `build/`, about 420 checks each): without the
`$` rule 16 checks fail, without `__ASSEMBLER__` 8, without the check of joined tokens 8,
with a writer that separates every pair over 128 bytes 32, and with every file treated as
assembly source 18.

## 6. Handoff (for the next sub-item)

- **Where things are:** sections 3 and 4; `slopcc/pp.h` documents the preprocessor's
  interface. The parser (14b) should consume `pp_next()` (fully replaced tokens,
  `TK_PRAGMA` for pragmas, `TK_EOF` at the end; `struct tok` has spelling, kind,
  punctuator code, file and line) instead of the `-E` text.
- **Next step:** 14b, the parser. Its corpus is every C source of every component
  (owner, §1 item 9): the sources `slopcc-diff` takes from the build's compile
  commands, with the GCC syntax they use (§1 item 10). Keep the source rules of
  section 3 for the compiler's own code.
- **Test inputs:** name C test data `NAME.c.in` (section 5, naming rule); only real
  test programs are `*.c`.
- **Build and test on the owner's Mac:** build and run in the x86-64
  `slopinux-dev:latest` container (the `:issues` tag no longer exists):
  `docker run --rm --platform linux/amd64 --user 1000:1000 -v "$PWD":"$PWD" -w "$PWD"
  slopinux-dev:latest sh -c 'make -j6 slopcc && make slopcc-test'` (a worktree also
  needs the main repository's `.git` mounted at its own path). On 2026-12-12
  `slopcc-test`, `slopcc-diff`, `slopcc-fuzz` and `scripts/analyze.sh` with
  `ANALYZE_ROOTS="slopcc tests/slopcc"` all ran there directly; earlier sessions used
  the x86-64 test VM (docs/DEPENDENCIES.md D-070). Do not run `make check` or
  `make run-tests` locally; CI runs them on every pull request.

## 7. Proposals awaiting the owner's confirmation

The owner's answers of 2026-12-06 settle every question asked so far (§1). What the
agents wrote on top of them to make the criteria testable is a proposal until the
owner confirms it:

| Point | Current state | Alternatives |
|---|---|---|
| Name of the archiver | its own command (owner); name proposed: **`slopar`**, after `slopas` and `slopld` | another name |
| How "built with slopcc alone" is proven (criterion 12.4) | proposed: the slopcc builds run with a `PATH` that holds only the slop tools and the non-compiler build tools, in the test VM or a Slopinux image, so that any call of `gcc`, `cc`, `cpp`, `as`, `ld` or `ar` fails; the build's compile and link commands are recorded and checked to name only `slopcc`, `slopas`, `slopld` and the archiver | only the recorded commands; or a build inside a Slopinux image, where GCC does not exist |
| Which `libsloplibc.a` stage 2 and stage 3 link (criterion 12.5) | proposed: each stage links the `libsloplibc.a` (and `start.o`) compiled by the stage before it — stage 2 the one stage 1 built, stage 3 the one stage 2 built — and the two archives must be byte-identical as well | all stages link one archive built by stage 1 |
| How the optimisation gain is measured (criterion 12.6) | proposed: the workload is the stage-2 `slopcc` compiling every C source of `libsloplibc.a` to objects; speed is the executed user-space instruction count of that workload, counted with QEMU's instruction-counting plugin (deterministic, so one run each), against the same compiler source built with optimisation off; size is the `.text` size of the `slopcc` binary; both thresholds (2x, 25%) are the owner's | wall time over several runs (noisy under emulation) |
| Diagnostics without a location (criterion 12.1) | proposed: only usage errors, an input that cannot be opened or read, a failure before any file is open and the "too many errors" line (§4) | — |
| C17 6.10.8.3 feature macros | proposed: `__STDC_NO_VLA__`, `__STDC_NO_ATOMICS__`, `__STDC_NO_THREADS__` defined from 14c, `__STDC_NO_COMPLEX__` from 14e (those features are not supported and no Slopinux source uses them) | supporting a feature instead (then its macro stays undefined) |
| The order and acceptance tests of the sub-items (§2) | proposed as in §2, with 14k (trap-on-undefined-behaviour instrumentation) after the component builds | another order |

Behaviour of 14a compared with GCC on the two questions of the review (`__LINE__` in a
macro invocation spanning several lines; macro arguments continuing past the end of an
included file): slopcc and GCC 16.2.1 agree on every input tried (cases
`line-multiline`, `args-include-end`, `name-include-end`), so nothing is open there.
Where slopcc is stricter than GCC (§4: `$`, universal character names, a backslash
at the end of a file, a form feed in a directive, …), the owner's strictness answer
(§1 item 14) applies.
