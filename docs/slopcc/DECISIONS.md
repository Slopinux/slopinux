# slopcc decisions

Decisions that apply only to slopcc. Numbers are shared with every other
decision file; the rules and the index of all decisions are in
[docs/DECISIONS.md](../DECISIONS.md).

---

## D-095 — slopcc: the original Slopinux C compiler (Stage 8 #14)

*Numbers D-088 to D-094 are allocated to parallel branches; this entry is D-095 on
purpose and is not renumbered.*

- **Date:** 2026-12-06 · **Status:** the owner decisions below (1–7, and the answers
  8–19 to the follow-up questions) are **owner-approved** (answered by the owner on
  2026-12-06; 8–19 relayed by the project member who forwards the owner's decisions).
  The engineering design is the agents' (within those decisions). ROADMAP.md Stage 8
  criterion 12 and sub-items 14a–14n follow the answers; the wording the agents added
  to make them testable is **proposed and awaits the owner's confirmation** (listed
  in docs/slopcc/README.md §8).
- **Problem:** D-064 put an original compiler into Stage 8 and left its scope and
  criteria to the owners. ROADMAP criterion 12 requires them before the work starts.
- **Owner decisions (2026-12-06):**
  1. Language: a C subset large enough for Slopinux's own C code (not a new language).
  2. Done for Stage 8 when it builds sloplibc, slopbox and slopsh, the results pass
     their existing test suites, and it builds itself (self-hosting).
  3. Written in C, so that it can compile itself.
  4. Parts: preprocessor, compiler, assembler and static linker, all original.
  5. Basic optimisation is required (not none).
  6. Delivered as a SPAM package (a build dependency that recipes declare), not part
     of the base image.
  7. It starts now, in parallel with the remaining SPAM work.
- **Owner answers to the follow-up questions (2026-12-06):**
  8. Basic optimisation is the fixed list — constant folding and propagation,
     dead-code elimination, register allocation — each with tests, plus a measured
     gain: the self-compiled compiler at least 2x faster and at least 25% smaller than
     when built without optimisation.
  9. All of Slopinux's C components are in scope, not only sloplibc, slopbox and
     slopsh: slopinit, sloplog, slopcrypto, slopuser, slopnet, slophello and the C test
     programs build with slopcc and pass their suites too.
  10. slopcc supports every GCC construct the sources use: `__attribute__`, the
      `__builtin_*` functions, `__int128` and `__asm__` (a subset sufficient for the
      existing uses). No source is rewritten to avoid them.
  11. sloplibc's two assembly files are accepted by slopcc's assembler (not rewritten).
      (There are four since the thread library; D-214.)
  12. slopcc implements trap-on-undefined-behaviour instrumentation itself, so the
      UBSan trap builds are built with slopcc too (new sub-item 14k).
  13. Commands: separate `slopas` (assembler) and `slopld` (static linker) commands
      exist as well as `slopcc`, the compiler that drives them; the archiver is its own
      command too (its name, `slopar`, is the agents' proposal). Packaging (separate
      binaries or one multi-call binary) is left to sub-items 14g/14h.
  14. Strictness: where GCC accepts something the C standard does not require (extra
      tokens after `#else`/`#endif`/`#ifdef`, `$` in identifiers, `#pragma once`, a
      variadic macro called with no variable arguments, signed overflow and too-large
      constants in `#if`, directives inside macro arguments, backslash-space-new-line),
      slopcc reports an error. A source that needs one of these is a finding to report,
      not a reason to relax slopcc silently. (Narrowed by D-214: `$` before a name in
      assembly input.)
  15. `__DATE__` and `__TIME__` stay fixed to the epoch values; `SOURCE_DATE_EPOCH` is
      not followed.
  16. No default include directories; recipes pass the paths explicitly.
  17. "slopcc builds sloplibc" means the C library `libsloplibc.a`; the Rust interface
      crate `sloplibc/rust/` stays with rustc.
- **Owner answers to the two questions of the 14b review (2026-12-06, relayed the same
  way as 8–17; implemented and detailed in D-111 and docs/slopcc/README.md §1):**
  18. Empty parameter lists (`int f();`) and old-style (K&R) function definitions are
      accepted fully, as C17 defines them; their constraint violations are errors.
  19. A `#pragma` (or `_Pragma`) the Slopinux sources do not use is an error, not
      ignored; accepted are only `GCC diagnostic push`, `pop` and `ignored "STRING"`.
- **Engineering design (agent, 2026-12-06; docs/slopcc/README.md §3):**
  - Component `slopcc/`; commands `slopcc` (compiler and driver with `-E`, `-S`, `-c`,
    linking), `slopas`, `slopld` and the archiver (answer 13); `slopcc -c` and linking
    invoke `slopas` and `slopld`.
  - Pipeline: preprocessor → recursive-descent parser building a typed syntax tree →
    semantic analysis → per-function three-address IR on virtual registers in basic
    blocks → optimiser → x86-64 back end with linear-scan register allocation → AT&T
    assembly text → original assembler (ELF64 relocatable objects) → original static
    linker and archiver (static `ET_EXEC`, the Makefile's link model). Assembly text
    in between lets each stage be tested against the GNU tools on identical input and
    matches the syntax of sloplibc's `.S` files.
  - The compiler's own code stays plain C17 without GCC extensions (below), although
    slopcc will support the extensions Slopinux's other sources use (answer 10).
  - The compiler's own code is plain C17 without GCC extensions, VLAs, bit-fields or
    floating point (docs/slopcc/README.md §3), so self-hosting does not depend on the extensions.
  - Preprocessor (14a): macro replacement with hide sets on token streams (C17
    6.10.3.4), one capped arena (256 MiB) per translation unit, explicit limits that
    end in a fatal `FILE:LINE` diagnostic (docs/slopcc/README.md §4), no output at all after an
    error. Trigraphs are replaced (C17 still requires it, as `gcc -std=c17` does).
    `#pragma once` is refused rather than ignored (the sources do not use it).
    `__DATE__`/`__TIME__` are fixed values for reproducible output (C17 6.10.8.1
    allows it). The predefined target macros are exactly those Slopinux's headers use
    plus the target identity, with GCC's values; `__GNUC__` is not defined. Include
    files that are not regular files are refused, so a FIFO or device cannot hang it.
    A file fully wrapped in one `#ifndef` guard is not re-read while the guard is
    defined.
- **Why:** a staged plan with one acceptance test per pull request keeps a large
  project reviewable and every step testable against GCC, which is a permitted
  build-time tool (DEPENDENCIES.md). Hide sets give the C17 no-recursion rule in a
  form that is easy to test against the standard's own examples.
- **Review fixes of the 14a pull request (2026-12-06, agents):** universal character
  names outside literals and `$` next to identifier characters are located errors
  (they were split silently into several tokens); every `-D`/`-U` option is its own
  `<command line>` line read without phases 1-2 (one option could swallow the next);
  the `-E` output reads back as the same tokens (separation of trigraphs, `\`+`u`,
  `$`; `/**/` after a line-final `\`; escaped `#line` file names that `#line` now
  reads back; a `#` from macro replacement is not put first on an output line, with
  one documented exception); a file ending in a backslash without a new-line and a
  form feed or vertical tab inside a directive (C17 6.10p5) are errors; the silent
  failure paths of `#include` and the push functions have diagnostics. The tests now
  check every diagnostic's location, read the output back, compare a sample with
  the binary, reach the expansion limit, and take the differential test's runs from
  the real build's compile commands (docs/slopcc/README.md §4, §6).
- **Second review round of the 14a pull request (2026-12-12, agent; work resumed after
  the pause of 2026-12-07):** (1) a line splice can leave `??` before a trigraph
  character inside a literal after phase 1 (`"?\`+new-line+`?="` is `"??="`); the `-E`
  writer wrote it verbatim, so the output preprocessed again changed the value (`"#"`).
  It now writes such a `?` as `\?` inside literals (`"?\?="`, same value; a `#pragma`
  body outside literals gets a space, on the 14a branch only: from 14b on such a pragma
  is refused, D-111; file names in markers and `__FILE__` get
  `\077`). **The agent's choice, awaiting the owners:** GCC 16.2.1 writes these literals
  unchanged, so for these inputs `slopcc -E` is not spelled like `gcc -E` (criterion
  12.2); GCC's own output is not re-readable (`"#"`, and the build's `-Werror` rejects
  the trigraph). No Slopinux source has such a literal (`slopcc-diff` unchanged).
  Alternatives: write what GCC writes (token-identical, value changes on a second
  pass); write the line splice again (`?\`+new-line+`?=`: same spelling after phase 2,
  but an extra physical line that the line markers must account for). (2) `__VA_ARGS__`
  outside the replacement list of a variadic macro (C17 6.10.3p5) is now an error
  wherever it occurs in processed text: as a macro name, in `#undef`, `#ifdef`,
  `#ifndef`, `defined`, evaluated `#if`/`#elif`, `#include`, `#line`, `#pragma`,
  `_Pragma`, macro arguments, ordinary text and `-D`/`-U`; skipped groups are not
  checked. An error, not a warning, because slopcc
  has none and §1 item 14 puts C17 before GCC (GCC 16.2.1 warns; it errs only with
  `-Werror` or `-pedantic-errors`, and it does not diagnose an evaluated `#elif`).
  **The agent's choice, awaiting the owners:** a `##` result that spells `__VA_ARGS__`
  is an error too (the identifier does not occur in the source text; GCC warns);
  the alternative is to accept it. **The agent's choice, awaiting the owners:**
  `__VA_ARGS__` in `#error` text is not diagnosed (it is tolerated like other text in
  `#error`, and the directive fails anyway; case `va-args-error`). GCC 16.2.1 does
  diagnose it (a warning, an error with `-Werror` or `-pedantic-errors`), and C17
  6.10.3p5 can be read as applying there; the alternative is to refuse it. Table in
  docs/slopcc/README.md §6. An independent review of the round (2026-12-12) added the
  case `trigraph-file-name` (every trigraph a splice can leave in a `#line` file name);
  the code is unchanged.
- **Open points:** none of the questions asked is open. The archiver's name and the
  wording the agents added to the criteria (how "slopcc alone" is proven, which
  `libsloplibc.a` the self-hosting stages link, how the optimisation gain is
  measured, the diagnostics without a location, the C17 6.10.8.3 feature macros, the
  order of the sub-items) are proposals awaiting the owner's confirmation, listed with
  the current state and the alternatives in docs/slopcc/README.md §8.
- **Consequences:** sloplibc's sources stay as they are (answer 10: slopcc supports
  what they use). `make check` gains `slopcc-test`, `slopcc-diff` and `slopcc-fuzz`;
  `repro-check` and `make analyze` cover slopcc. The 14a differential test uses the
  build compiler (`$(CC) -E`) with the real build's options as the reference.

## D-111 — slopcc's parser and syntax tree (Stage 8 #14b)

*Renumbered from D-099 on 2026-12-07: `main` had taken that number for a different
decision.*

- **Date:** 2026-12-06 · **Status:** agent decision (engineering design inside the
  owner's decisions of D-095; the owner decided on 2026-12-06 that slopcc supports the
  GCC constructs the sources use).
- **Problem:** sub-item 14b needs a parser for C17 and the GCC syntax of Slopinux's
  sources, a tree the later stages consume, a way to test it exactly, and bounds that
  hold on hostile input.
- **Options considered:** a parser generator (no: no third-party tool in the
  compiler, and C's typedef ambiguity needs the symbol table inside the parser anyway);
  recursive descent with scopes kept while parsing (chosen); parsing first and
  resolving names in a later pass (impossible for C: `T * x;` cannot be parsed without
  knowing whether `T` is a typedef in scope); error recovery that resynchronises at `;`
  and `}` (more messages per run, but cascades and loops that must be proven to
  progress on any input) against stopping at the first syntax error (chosen).
- **Choice:**
  - Recursive descent, precedence climbing for binary operators; the token source is
    the preprocessor's `pp_next()` with up to three tokens of lookahead; keywords are
    marked on the shared identifier table, pragmas leave the stream there (the
    preprocessor passes on only the `GCC diagnostic` forms the sources use and refuses
    every other pragma, relayed owner answer of 2026-12-06, docs/slopcc/README.md §1 item 19).
  - Scopes while parsing (C17 6.2.1): each identifier has a stack of bindings for the
    ordinary name space and one for tags; a scope is the list of its bindings, popped
    in O(bindings). The parser binds every declaration from the end of its declarator,
    tags at their first appearance, enumeration constants after their enumerator, and
    re-opens a function's prototype scope as the outermost scope of its body. So every
    identifier node points to its declaration and every struct type to one `struct
    tag`; the parser reports what it finds while binding (undeclared identifier, tag
    redefinition and kind mismatch); everything else is 14c (docs/slopcc/README.md §5).
  - Declarators are collected as a list of derivations and applied inside out:
    pointers, then suffixes right to left, then the nested declarator's derivations.
    Types are values (qualifying or naming one copies it; a typedef name is a copy
    that records the typedef for printing), struct and union identity is the tag.
  - Tree: one `struct node` with a kind, file, line and generic operand slots; no
    conversions are inserted and operands stay as written (14c adds explicit
    conversion nodes, so the operand types before conversion stay available for the
    trap-on-undefined-behaviour instrumentation of 14k). Struct, union and enum
    definitions become `N_TAGDEF` items of the enclosing block or translation unit at
    the point they are completed, so a dump lists them flat.
  - Memory: everything comes from the translation unit's capped arena (256 MiB).
    Bounds: one combined nesting limit of 512, counted by twelve functions, such that
    every cycle of the parser's call graph passes through a counted call (true by
    construction and checked on the source by `slopcc-parse-test`, which reads the
    call graph; the two exceptions, `parse_binary`'s precedence levels and the
    file-scope-only call of `function_definition`, are bounded); a depth limit of
    exactly 1024 for expression and type trees, where array sizes, parameter types,
    type operands and designators count into the depth, so no later recursive walk
    over the tree can exhaust the stack; counts of parameters, arguments, members,
    enumerators, tokens and string length. Sequences that are not nesting — `else if`
    chains, runs of labels, `_Alignas` and attribute lists — are built in loops in
    linear time and stored flat.
  - Errors: a syntax error is fatal (after it the token source returns end of input, so
    every loop ends); errors that leave the grammar intact are reported and parsing
    goes on (at most 20). "Not supported yet" diagnostics are separate (their own
    limit of 200, not counted in the 20) and only cover GCC syntax no source uses.
  - GCC constructs (owner, 2026-12-06): `__attribute__` in specifier lists, after
    declarators, after `struct`/`union`/`enum` and their lists, and as a statement;
    the attributes `noreturn`, `noinline`, `fallthrough`, `format`, `packed`,
    `aligned` are kept in the tree, any other is an error. `__builtin_*` calls from a
    fixed table (`va_arg` takes a type name, `offsetof` a type name and a member
    designator) with their signatures for 14c; `__builtin_va_list` is a predefined
    typedef for `struct __va_list_tag [1]` as in the x86-64 SysV ABI. `__int128` is an
    integer type. `__asm__` statements with operands and clobbers.
  - Test form: `slopcc --dump-tree` writes the tree as stable text (types in words,
    every identifier with the line of its declaration), the oracle of hand-written
    cases. The whole-source test checks the declared types against GCC with
    `__builtin_types_compatible_p` on the preprocessed sources.
- **Why:** a C parser cannot be correct without the scopes, so keeping them in the
  parser is the smallest correct design; stopping at the first syntax error makes
  termination on hostile input easy to show and the diagnostics exact; one combined
  recursion limit and a tree-depth limit bound the C stack of this and every later
  stage with two numbers.
- **Deliberate limits** (kept after the 14b review, as the managing agent relayed):
  - one syntax error per run (above);
  - locations are lines only: no columns, so the trap messages of 14k will name lines
    only unless columns are added later (docs/slopcc/README.md §7);
  - multi-character character constants are refused (as in `#if`; no source uses
    them, and their value is implementation-defined);
  - a struct, union or enum tag declared in a parameter list is accepted without a
    warning (its scope ends with the list, C17 6.2.1p4; GCC warns);
  - the hard limits: nesting 512 (bounds the C stack of the parser), tree depth 1024
    (bounds every later recursive walk over expressions and types), 1,024 parameters
    and 1,024 arguments (bound the per-call work of 14c's argument checks and the
    parameter lists of a dump line). After the flattening above, the length of a
    statement list, an `else if` chain or a label run is bounded only by the token
    limit and the arena, and costs linear time.
- **Function forms and pragmas** (relayed owner answers, docs/slopcc/README.md §1 items 18-19):
  `f()`, prototypes and old-style definitions are all accepted and kept apart in the
  tree (`type->proto`), with the constraint violations of C17 6.7.6.3 and 6.9.1 as
  errors; every pragma but `GCC diagnostic push|pop|ignored "..."` is an error in
  `-E` and in the parser.
- **Consequences:** 14c works on a tree whose names are resolved and whose declarations
  are typed, and adds expression types, conversions and constant values. A file with
  several syntax errors reports only the first. Recursion over the tree in later
  stages stays bounded by CC_MAX_NEST plus CC_MAX_TREE_DEPTH levels. `make check` gains
  `slopcc-parse-test`, `slopcc-parse` and `slopcc-parse-fuzz`.
- **Review round of 2026-12-12** (the maintainer's finding on the 14b pull request):
  the parser refused a static assertion as the declaration of a `for` statement, but
  C17 allows it: a `static_assert-declaration` is a declaration (6.7) and declares no
  identifier, so the storage-class constraint of 6.8.5p3 does not apply to it (GCC
  16.2.1 with `-std=c17 -pedantic-errors` accepts `for (_Static_assert(1, ""); 0; )
  {}`). The for-clause now goes through `parse_declaration`, which already parses a
  static assertion; the tree keeps the same `N_STATIC_ASSERT` node as at file and block
  scope, as the `for`'s `a` operand, dumped under `init:` like any declaration (the
  agent's choice, awaiting the owners: it follows how the parser already represents a
  static assertion). Whether its value is nonzero is checked by 14c, as for every
  other static assertion.

## D-200 — slopcc supports the thread features Slopinux's sources use

- **Date:** 2026-12-19 · **Status:** the two owner decisions below are
  **owner-approved**; how far each feature goes is the agents' choice where marked.
- **Problem:** `main` gained a thread library (PRs #228 to #243). sloplibc, its tests and
  the Rust port use `_Thread_local`, `_Atomic`, the `__atomic_*` builtins,
  `__builtin_thread_pointer`, `__builtin_trap` and an `__asm__` outside a function. slopcc
  refused all of them except the syntax of `_Thread_local`.
- **Owner decisions:**
  1. (2026-12-16, GitHub issue #283) The thread and Rust stack merges first; slopcc gains
     `_Thread_local` support (static and external objects, local-exec model, enough for
     static executables) before its own stack merges. This replaces the earlier decision
     that `_Thread_local` stays unsupported.
  2. (relayed by the project member who forwards the owners' decisions, 2026-12-19)
     slopcc, slopas and slopld also gain support for the other thread features Slopinux's
     sources now use: `_Atomic`, the `__atomic_*` builtins, `__asm__` outside a function,
     `__builtin_thread_pointer`, `__builtin_trap` (used by `rust-port/platform.c`), and in
     the assembler and linker the `%fs` register, the `lock` prefix, `@tpoff`/`@gottpoff`
     and thread-local sections. sloplibc keeps using them. Each feature is added in the
     pull request of the layer it belongs to and merged upward, so that every pull request
     of the stack passes on its own.
- **Parser (14b):**
  - `_Atomic` is a qualifier in declaration specifiers: one more bit, `Q_ATOMIC`, in
    `type->quals`, dumped as `_Atomic`. C17 6.2.5p27 and 6.7.3 keep atomic types apart
    from the qualified ones; that difference is for semantic analysis.
  - `__asm__ ( string-literal ) ;` at file scope is an `N_ASM` item of the translation
    unit with only its template (GCC's "Basic Asm": no `%` substitution).
  - `__builtin_trap`, `__builtin_thread_pointer`, `__atomic_load_n`, `__atomic_store_n`,
    `__atomic_exchange_n`, `__atomic_compare_exchange_n`, `__atomic_add_fetch` and
    `__atomic_sub_fetch` are entries of the builtin table (`slopcc/builtin.c`), parsed like
    every other builtin with a fixed number of operands.
  - `_Thread_local` already parsed; nothing changed.
- **The agent's choices in the parser, awaiting the owners** (each the most conservative
  reading: what the sources use is accepted, the rest is refused with a diagnostic):
  - the `_Atomic ( type-name )` specifier (6.7.2.4) is refused; the alternative is to
    accept it as the same atomic type;
  - `_Atomic` after `*` or inside an array parameter's `[ ]` is refused; the alternative
    is to accept atomic pointers;
  - operands on an `__asm__` outside a function are refused; the alternative is to accept
    them (GCC 16.2.1 does). Qualifiers there (`volatile`, `inline`, `goto`) are refused,
    as in GCC;
  - every other `__atomic_*` and `__sync_*` name stays undeclared; the alternative is the
    whole family of GCC's documentation.
- **Why:** refusing what no source uses keeps code out of slopcc that nothing would test,
  and each refusal names the construct, so a source that starts to need one shows up as
  an exact error.
- **Consequences:** `slopcc-parse` reads every source again. Code generation for these
  constructs belongs to the sub-items above (14d to 14h), which the second decision covers.

---

## D-214 — slopcc preprocesses assembly sources (`.S`)

Recorded as D-201 on 2026-12-19; renumbered on 2026-12-19 because another open pull
request had taken that number.

- **Date:** 2026-12-19 · **Status:** the three owner decisions below are
  **owner-approved**; the rest is the agent's choice, awaiting the owners.
- **Problem:** since the thread library on `main`, sloplibc's `sigreturn.S` and
  `thread-start.S` write `$SLOP_SYS_clone`: the immediate sign directly before a macro.
  `slopcc -E`, which prepares `.S` files for `slopas`, read every input as C and refused
  that `$` (D-095 item 14). It also did not define `__ASSEMBLER__`, so `slop_syscall.h`,
  which both files include, gave its C functions to the assembler. D-200, recorded in the
  parser's pull request, is the general decision that the toolchain gains the
  thread-related features Slopinux's sources use.
- **Owner decisions** (relayed by the project member who forwards the owners' decisions,
  2026-12-19):
  1. slopcc recognises assembly input by the `.S` file ending, as GCC does, and not by a
     command-line option.
  2. slopcc predefines `__ASSEMBLER__` as 1 in that mode, and only in that mode.
  3. In assembly input only, a `$` directly before an identifier is a token of its own
     and the identifier is an ordinary identifier subject to macro expansion, with no
     space inserted between `$` and the expansion in the `-E` output. `a$b`, `a$`, `1$`,
     `x$N` and an invalid `$ ## x` paste stay refused there; in C input nothing changes.
- **Relation to D-095 item 14:** this narrows "`$` in identifiers is an error" for
  assembly input only. For C the item stays in force as it is.
- **The agent's choices, awaiting the owners** (GCC is 16.2.1):
  1. *Suffix:* exactly `.S`, compared with case. `.s`, `.sx` and everything else is C.
     Alternative: also `.sx`, which GCC treats like `.S`.
  2. *Includes:* the main file's name decides for the whole translation unit. A `.h`
     included from a `.S` is read as assembly; a `.S` included from a `.c` is read as C.
     This follows from "as GCC does" in decision 1, which does not mention includes.
     Alternative: decide for each file by its own name.
  3. *`$` before a number* (`$134`) is accepted in assembly input, because
     `thread-start.S` has `mov $134, %edi`. It was refused like `$NAME`. There is no
     alternative that leaves the source as it is.
  4. *`$$N` and `$$1`* are accepted: the second `$` is directly before a name or number,
     and `$$` alone was never refused. Alternative: refuse a `$` after a `$`.
  5. *`$N$N` and `1$N`* are refused, because the second `$` follows an identifier or
     number (decision 3's `x$N`). The same holds when macro replacement joins the two: with
     `#define G(x) x`, `G(a)$N`, `G(1)$N` and `G(a)$` are errors at the `$`. Alternatives:
     accept them, as GCC does (`a$56`), or write a space between them, which would give the
     assembler two words where GCC gives one.
  6. *`$` before a literal with a prefix* (`$L"x"`, also `u`, `U`, `u8` and character
     constants) stays refused: what follows is not an identifier. That includes a literal
     that macro replacement puts there (`$LS` with `#define LS L"x"`). Alternative: accept
     it, as GCC does.
  7. *`$` in `#if`, `#elif`, `#define`, `#undef` and `#ifdef` names* stays an error, as in
     GCC; only the text differs from C input (`invalid token in #if expression`, `macro
     names must be identifiers`). There was no reason to build anything else.
  8. *Other predefined macros* are the same as for C. Alternative: follow GCC, which for a
     `.S` file does not define `__STDC_VERSION__` and does define `linux` and `unix`.
  9. *Not built*, because no Slopinux source needs them; GCC accepts all three in a `.S`
     file: lines such as `# comment` that are not directives, a lone `'`, and `#y` in a
     function-like macro where `y` is not a parameter. They are the same errors as in C.
     Alternative: accept them in assembly input.
  10. *Known limitation:* for choices 5 and 6, white space around an empty argument or
      macro inside another macro is not seen. With `#define PAIR(x, y) x y`, `PAIR(a,)$N`
      is refused, where GCC writes `a $56`. A space before the `$` avoids the error.
      Alternative: carry that white space through argument substitution.
  11. *Modes other than `-E`* (14b: `--dump-tree`) refuse a main file whose name ends in
      `.S` before they read it: `only -E reads assembly source (.S): FILE` and the usage
      text, exit status 2. Assembly is not C, and no mode assembles yet. Alternative:
      read the file as C, whatever its name.
- **Why:** `$` is AT&T syntax for an immediate operand, so directly before a name it does
  not belong to the name. After a name it could, and there item 14's reason holds: slopcc
  reports it and does not split one word silently. The file name already says which
  language it is.
- **Consequences:** no build rule or command form changes. `pp->assembly` (`slopcc/pp.h`)
  is set from the main file's name and reaches the lexer, the `##` check, the `-E` writer
  and the predefined macros. The `-E` output of a `.S` file reads back as the same tokens
  only as assembly, so under a `.S` name. `slopcc-diff` covers the `.S` files of
  the build, tokens and objects (docs/slopcc/README.md §6).
