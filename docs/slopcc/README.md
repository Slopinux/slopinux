# slopcc — the Slopinux C compiler

Stage 8 work item #14 (D-064, D-095). `slopcc` is an original C compiler, so that
packages can be built from source on Slopinux itself. It is written from the C17
standard (ISO/IEC 9899:2018), the x86-64 System V ABI and the ELF specification. No
code from GCC, Clang, TCC, chibicc, lcc, 8cc, cproc, QBE or any other compiler,
assembler or linker is pasted, ported or transliterated (AGENTS.md §3).

**State (2026-12-06):** sub-items 14a — the lexer and the preprocessor (`slopcc -E`) — and
14b — the parser and syntax tree (`slopcc --dump-tree`, §5). Nothing compiles yet:
without `-E` or `--dump-tree`, `slopcc` refuses with exit status 2. The owner
answered the compiler questions on 2026-12-06 (§1). ROADMAP.md Stage 8 criterion 12 and
the plan below follow those answers; the parts of the wording the agents added to make
the criteria testable are marked *proposed* and await the owner's confirmation (§8).
The compiler work was paused on 2026-12-07 and resumed on 2026-12-12 with the second
review round of 14a (the `-E` spelling of literals in which a line splice leaves a
trigraph, and the reserved uses of `__VA_ARGS__`; §4, §6, D-095).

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

## 2. Plan

One pull request per sub-item, each with its own acceptance test. The criteria they
add up to are ROADMAP.md Stage 8 criterion 12. The order and the acceptance tests are
the agents' plan (*proposed*, §8); the scope they implement is the owner's (§1).

| # | Sub-item | Acceptance test |
|---|---|---|
| 14a | Criteria and plan; component; lexer and preprocessor (`slopcc -E`) | `slopcc-test` (a case for every rule of C17 6.10, table in §6; every C17 6.10.3.5 example), `slopcc-diff` (token-identical to `gcc -E` with the real build's options on every C source an audited binary compiles), `slopcc-fuzz` (12,000 generated inputs, UBSan build, -E output read back, a sample through the binary) |
| 14b | Parser: declarations, declarators, types, statements, expressions, initializers, the GCC syntax the sources use (`__attribute__`, `__asm__`, `__int128`, `__builtin_*` calls) → syntax tree | every C source of every component (the `slopcc-diff` set) parses; a syntax-tree dump of hand-written cases matches exactly; malformed cases give FILE:LINE diagnostics; ≥ 10,000 generated inputs without crash or hang |
| 14c | Semantic analysis: scopes, types, conversions, integer constant expressions, `sizeof`/`_Alignof`/`offsetof`, struct and union layout of the x86-64 SysV ABI, `_Static_assert`, `__int128`, the attributes the sources use | `slopcc -fsyntax-only` accepts every C source above; size, alignment and member offsets of every struct and union in Slopinux's headers equal GCC's (generated probes); every constraint violation of a case list is diagnosed. *Proposed:* from 14c `slopcc` defines `__STDC_NO_VLA__`, `__STDC_NO_ATOMICS__` and `__STDC_NO_THREADS__` (C17 6.10.8.3): variable length arrays and `<threads.h>` are not supported and no Slopinux source uses them; `_Atomic` is supported only as far as the sources use it and there is no `<stdatomic.h>` (D-200) |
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
| `tests/slopcc/` | case runners and cases (`cases/` preprocessor, `parse/` parser), differential test, whole-source parse test, fuzz drivers |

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
  for 14e; character constants (plain one char, signed; `L`, `u`, `U`); string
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
| `__atomic_load_n` (`RELAXED`, `ACQUIRE`), `__atomic_store_n` (`RELEASE`) | `sloplibc/src/exit.c`, `mutex.c`, `pthread.c`, `stdio.c`, `thread.c`, `userdb.c`, `tests/sloplibc/libc-test-pthread.c`, `libc-test-stdio.c`, `libc-test-thread.c` (on `int`, `unsigned long` and function pointers) | type-generic builtin calls | 14c (types), 14f |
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
  8,000,000 tokens (the arena usually stops first), 16 MiB code units of one string.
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
| `slopcc-diff` | `tests/slopcc/diff_gcc.py`: the runs are the real build's compile commands (`make -n -B` of every ELF-audit stamp, which executes nothing): every C and assembly (`.S`) source an audited binary compiles — every component, every variant (`-DSLOP_MALLOC_DEBUG=1`, `-DSLOPLOG_TEST`, …), every test program — preprocessed by `$(CC) -E` with that command's options (minus the ones that write files, so GCC gets the build's predefined macros: `-O2`, `-fno-pie`, …) and by `slopcc -E` with its `-I`/`-D`/`-U` options; compared as token sequences (white space and line markers ignored), the first difference printed. Commands whose options give GCC the same predefined macros (`-dM`) run once. For a `.S` file, the `slopcc -E -P` text and the file itself, both assembled by `$(CC) -c`, must also give byte-identical objects. It fails if a C or `.S` source under a component directory is compiled by no audited binary (except the five listed in `NOT_BUILT` with their reasons: the two files of the toolchain probe and three deliberately non-conforming ELF-audit fixtures; and the case inputs of `slopcc-test`), if a required component has no run, or if there are fewer than `MIN_RUNS` runs (224 on 2026-12-06, after `main` added `sloplibc/src/at.c`; 236 with the parser's 11 sources and `tests/slopcc/parse-fuzz.c`, 14b; 332 on 2026-12-19, after `main` came in and with the 4 runs of `.S` files) |
| `slopcc-fuzz` | `build/bin/slopcc-pp-fuzz` (UBSan traps, preprocessor in-process): interface checks first (the input-nesting limit of `pp_push_file`, `pp_push_buffer` and `pp_push_command_line` gives a diagnostic; the expansion limit is reached with a 1 GiB arena); every input file preprocesses without error; then 12,000 generated inputs (token soup with directives, macro definitions, broken literals and comments, splices, trigraphs, splices that leave a trigraph in a literal, stray bytes, universal character names, `$`, exponential expansions, deep nesting, half of it as assembly source; and real sources, sloplibc's `.S` files among them, with random mutations) under an 8 MiB arena. Checked for each input: `pp_write_text()` fails exactly when errors were reported; every diagnostic is `FILE:LINE: error: ...` and their number equals the error count; under 30 s per input; the `-E` output reads back as the same token sequence (a `\?` the writer puts into a literal counts as `?`; every accepted token-soup input, every 4th accepted mutated source; those few whose output must start a line with a `#` from macro replacement, §4, are counted instead); every 97th input gives the same result again; every 40th input also goes through the real `slopcc` binary, which must give the same output and status 0, or status 1, no output and the same diagnostics (inputs that only the 8 MiB limit rejects are skipped). A hang fails by `timeout 600` |
| `slopcc-parse-test` | `tests/slopcc/test_parse.py` (14b): first a check on the source: the call graph of the parser's files must have no cycle of calls outside a counted nesting level except the two bounded ones (§5, Limits). Then every `tests/slopcc/parse/*.c.in` with its exact tree (`.tree`, status 0; 20 cases) — declarators read inside out, every specifier combination, typedef names and their scopes (hiding in inner blocks, `T T = sizeof(T)`, enumeration constants, `int (T)` parameters), statement scopes (`scopes`), `sizeof`/cast/compound-literal ambiguity, the dangling `else`, flat `else if` chains and label runs (`chains`), labels named like typedefs, struct/union/enum and tag scopes, initializers and designators, every operator's precedence and associativity, constants and their types, statements, functions, `__func__` (`func`), the three function forms and old-style definitions (`oldstyle`), static assertions at file and block scope and as a `for` statement's declaration (`for-static-assert`), `_Generic`, the GCC constructs with attribute positions and the thread features of D-200 (`threads`); every malformed translation unit of `parse/malformed.cases` (118: old-style constraint violations, malformed static assertions in a `for` statement, implicit `int`, bad specifier combinations, nested tag redefinitions, attributes GCC ignores or refuses, function specifiers on parameters, assignment to a non-unary expression, undeclared names, invalid constants and literals, unknown attributes, refused pragmas, the not-yet-supported asm forms, the refused forms of `_Atomic` and file-scope `__asm__`, the atomic builtins' argument counts, …) with exact diagnostics and status 1; generated cases for the command line (a `.S` file is refused), `-o`, every limit of §5, 38 recursive constructs 200,000 levels deep, 100,000-long `else if` chains, `case` runs and label runs, the tree-depth boundary for 8 kinds of tree, and 200,000-item `_Alignas` and attribute lists (linear time). All on `slopcc` and `slopcc-ubsan` (450 checks) |
| `slopcc-parse` | `tests/slopcc/parse_sources.py` (14b): every run of `slopcc-diff` except those of `.S` files (every C source of every component and test program with its build's `-I`/`-D`/`-U` options) plus the four C sources of `NOT_BUILT` with their own options, through `slopcc --dump-tree`: each must exit 0 without diagnostics, and no "not supported yet" diagnostic is allowed. GCC is the oracle for the declarations (`tests/slopcc/oracle.py`): every file-scope declaration and typedef and every member of a file-scope struct or union that a name reaches (a named tag, a typedef of an anonymous tag, the parent of an anonymous member) is checked with `_Static_assert(__builtin_types_compatible_p(__typeof__(NAME) *, CTYPE *))`, pointer types so that qualifiers and array element types count, against the type slopcc read (written back as C by `tests/slopcc/treetypes.py`), at least `MIN_ORACLE` (43,000) checks; every declaration and type name it cannot check is counted by class and printed (block-scope declarations, bit-fields, members of unreachable anonymous tags, types not expressible from the dump, old-style parameters, type names in casts, `sizeof`, `_Alignof`, compound literals, `_Generic`, `va_arg`, `offsetof`) |
| `slopcc-parse-fuzz` | `build/bin/slopcc-parse-fuzz` (UBSan traps; preprocessor, parser and dump in-process): the C sources of `slopcc-fuzz` unchanged without error, then 12,000 generated inputs — a quarter each: grammar-directed random programs (thread-local and atomic objects, atomic builtins, file-scope `__asm__`, static assertions among the declarations and as a `for` statement's declaration; a quarter of them damaged by deleted, repeated or inserted tokens); C token soup, some of it deep nesting of one of 29 recursive constructs up to the input size; mutated sources; well-formed standard C programs that must be accepted — under a 64 MiB arena; checked: `cc_parse()` fails exactly when errors were reported, an accepted input dumps, every diagnostic is located and their number equals the error count, under 30 s per input, every 97th input gives the same tree and diagnostics again. Every fourth standard C program is saved and `tests/slopcc/fuzz_gcc_check.py` requires `gcc -std=c17 -pedantic-errors -fsyntax-only` to accept it (at least 500). A hang fails by `timeout 900` |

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

On the arm64 Mac of D-070, `slopcc`, `slopcc-ubsan` and both fuzz drivers ran directly
in the x86-64 `slopinux-dev:latest` container on 2026-12-12, and so did the six targets
above (earlier sessions used the x86-64 test VM, see the handoff below); CI runs them
too.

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
and the `.S` files (D-214) and `main` merged, 335 runs of 294 sources (3,379,627 tokens). The literals of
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

## 7. Handoff (for the next sub-item)

- **Where things are:** sections 3-5; `slopcc/pp.h` (preprocessor) and `slopcc/cc.h`
  (parser: types, declarations, tree nodes, builtins, scopes) document the
  interfaces; `cc_parse()` fills `struct parser`'s `top` list with `N_DECL`,
  `N_FUNCDEF`, `N_TAGDEF`, `N_STATIC_ASSERT` and `N_ASM` items; `slopcc/dump.c` shows how to
  walk every node kind.
- **Next step: 14c, semantic analysis** (its decision record is D-113). It works on the tree as the parser leaves it:
  names are resolved (`node->decl`, `type->tag`, `type->tdef`), declarations are typed,
  expressions are not. What 14c adds and checks is listed in §5 ("What the parser does
  and what 14c does"). Points to keep: insert explicit conversion nodes rather than
  changing operands (14k needs the types before conversion); compute a struct's layout
  when its definition completes (`N_TAGDEF` order), so that nested struct members do not
  make the layout recursive; normalise typedef copies (`type->tdef`) before comparing
  types; use `decl->prior` for redeclarations in the same scope; the builtins'
  signatures are in `slopcc/builtin.c`; `__builtin_va_list` is `struct __va_list_tag
  [1]` (24 bytes). 14c's acceptance test (`-fsyntax-only` on every source, layouts
  against GCC probes) can reuse `parse_sources.py`'s job list and its GCC oracle.
- **What 14c must add for the 14b review's handed-over points:**
  - *Qualifiers through an array typedef* (C17 6.7.3p10): `typedef int A[3]; const A
    x;` gives `x` the type "array of 3 const int". The parser keeps the type as written
    (the typedef's copy with `Q_CONST` on the array, dumped `const A@1`); 14c moves
    such qualifiers to the element type when it normalises typedef copies, which it
    has to do anyway before comparing types. It is left to 14c because only type
    comparison, assignment and layout depend on it, and doing it in the parser would
    lose the written form that diagnostics should show.
  - *Function forms* (§1 item 18; `type->proto`: `FN_PROTOTYPE`, `FN_EMPTY`,
    `FN_OLDSTYLE`): a call to a function without a prototype (`FN_EMPTY` or
    `FN_OLDSTYLE`) applies the default argument promotions (6.5.2.2p6) and does not
    check the argument count; a call through a prototype converts as by assignment
    (6.5.2.2p7). Compatibility (6.7.6.3p15): a prototype and a `()` declaration are
    compatible when the prototype has no `...` and every parameter type is
    compatible with its promoted type; a prototype and an old-style definition when
    the counts agree and each prototype parameter is compatible with the promoted
    type of the definition's parameter (`d->type->params`, declared types in
    identifier-list order, unpromoted). Inside an old-style definition each
    parameter has its declared type, adjusted as usual (arrays and functions to
    pointers, 6.7.6.3p7-8); the caller passes the promoted type, so the callee
    converts on entry (14f).
  - *Scopes:* `node->scope` of an `N_BLOCK` and `tag->scope` say where a tag belongs;
    tags of a parameter list or a statement's own scope have no item list of their
    own, so their layout is computed at their `N_TAGDEF` like any other.
  - *`__func__`* is an ordinary declaration (`block->decl` of a function body):
    `static const char __func__[N]` with its string initializer.
  - *A static assertion as a `for` statement's declaration* (review round of
    2026-12-12): the `for`'s `a` operand can be an `N_STATIC_ASSERT`, besides `N_DECL`
    and `N_EXPR`. 14c evaluates it like every other static assertion, so a false one
    there (`void f(void) { for (_Static_assert(0, "false"); 0; ) {} }`) must give
    `FILE:1: error:` with the assertion's message, as GCC does ("static assertion
    failed"); it needs its own case in 14c's semantic checks. The storage-class
    constraint of C17 6.8.5p3 on the other declarations in that position is 14c's
    too (§5), and does not apply to the static assertion.
  - *Locations are lines only.* Every diagnostic and every node has a file and a
    line, no column; the trap messages of 14k will therefore name lines only unless
    columns are added to the token (a change to the lexer and `struct tok`, then to
    every node).
- **Test inputs:** name C test data `NAME.c.in` (section 6, naming rule); only real
  test programs are `*.c`. Parser cases are in `tests/slopcc/parse/`; their expected
  trees were produced by slopcc and then checked by hand line by line (the review that
  matters: a wrong expected tree hides a bug), so check a new `.tree` the same way.
- **Build and test on the owner's Mac:** build and run in the x86-64
  `slopinux-dev:latest` container (the `:issues` tag no longer exists):
  `docker run --rm --platform linux/amd64 --user 1000:1000 -v "$PWD":"$PWD" -w "$PWD"
  slopinux-dev:latest sh -c 'make -j6 slopcc && make slopcc-parse-test'` (a worktree
  also needs the main repository's `.git` mounted at its own path). On 2026-12-12
  `slopcc-test`, `slopcc-diff`, `slopcc-fuzz`, `slopcc-parse-test`, `slopcc-parse` and
  `slopcc-parse-fuzz` ran there directly, and on the 14a branch also
  `scripts/analyze.sh` with `ANALYZE_ROOTS="slopcc tests/slopcc"`; earlier sessions
  used the x86-64 test VM (QEMU TCG in the container, the repository over 9p;
  docs/DEPENDENCIES.md D-070 and the `experiments/rust-rewrite` branch's
  `scripts/dev-container/vm-run.sh`), which stays the fallback if a binary stops with
  SIGTRAP (exit 133) under Rosetta. Times in the TCG VM on 2026-12-07:
  `slopcc-parse-test` 65 s, `slopcc-parse` 113 s, `slopcc-parse-fuzz` 73 s plus 87 s for
  its GCC check. Do not run `make check` or `make run-tests` locally; CI runs them on
  every pull request.

## 8. Proposals awaiting the owner's confirmation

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
| C17 6.10.8.3 feature macros | proposed: `__STDC_NO_VLA__`, `__STDC_NO_ATOMICS__`, `__STDC_NO_THREADS__` defined from 14c, `__STDC_NO_COMPLEX__` from 14e (variable length arrays, `<threads.h>` and complex types are not supported; `_Atomic` is only in part, D-200) | supporting a feature instead (then its macro stays undefined) |
| The order and acceptance tests of the sub-items (§2) | proposed as in §2, with 14k (trap-on-undefined-behaviour instrumentation) after the component builds | another order |

Behaviour of 14a compared with GCC on the two questions of the review (`__LINE__` in a
macro invocation spanning several lines; macro arguments continuing past the end of an
included file): slopcc and GCC 16.2.1 agree on every input tried (cases
`line-multiline`, `args-include-end`, `name-include-end`), so nothing is open there.
Where slopcc is stricter than GCC (§4: `$`, universal character names, a backslash
at the end of a file, a form feed in a directive, …), the owner's strictness answer
(§1 item 14) applies.
