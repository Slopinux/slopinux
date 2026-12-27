# slopcc decisions

`slopcc` has [its own repository](https://github.com/Slopinux/slopcc) (D-255, D-278). New decisions
about it are made there, in its `docs/slopcc/DECISIONS.md`. This file stays because the
[index](../DECISIONS.md) names its entries; the files that it mentions are in that repository.

---

## D-095 — slopcc: the original Slopinux C compiler (Stage 8 #14)

*Numbers D-088 to D-094 are allocated to parallel branches; this entry is D-095 on
purpose and is not renumbered.*

- **Date:** 2026-12-06 · **Status:** the owner decisions below (1–7, and the answers
  8–29 to the follow-up questions) are **owner-approved** (answered by the owner on
  2026-12-06 and 2026-12-07; 8–29 relayed by the project member who forwards the
  owner's decisions). The engineering design is the agents' (within those decisions).
  ROADMAP.md Stage 8 criterion 12 and sub-items 14a–14n follow the answers, including
  the wording the agents added to make them testable (approved as proposed, 24–29).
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
      command too (named `sloparc`, item 23). Packaging (separate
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
- **Owner answers to the three questions of the 14c review and to the agents'
  proposals (2026-12-07, relayed by the project member who forwards the owner's
  decisions; implemented in D-113 and docs/slopcc/README.md §1, §9):**
  20. A function defined with an identifier list (or `()`), assigned or compared with a
      prototype type, follows C17 6.7.6.3p15 as the text reads, not GCC: `int (*p)(double)
      = f;` with `int f(a) short a; {...}` is rejected.
  21. A prototype with `...` and an old-style definition with the same named parameters
      are accepted in both orders, as the C17 text gives.
  22. What GCC `-pedantic-errors` refuses although C17 makes it no constraint (casting a
      function pointer to `void *`, a qualified function type through a typedef, `void
      main`, a `_Noreturn` function that returns) is accepted: C17 is the reference.
  23. The archiver command is named `sloparc`.
  24. Criterion 12.4 ("built with slopcc alone"), 25. criterion 12.5 (each self-build
      stage links the `libsloplibc.a` built by the stage before it, both archives
      byte-identical), 26. criterion 12.6 (optimisation gain by executed instruction
      count and `.text` size), 27. criterion 12.1 (the diagnostics allowed without a
      location, the memory-limit message included), 28. the C17 6.10.8.3 feature
      macros, 29. the order and acceptance tests of the sub-items: approved as proposed
      (wording in docs/slopcc/README.md §1 items 24-29 and ROADMAP.md criterion 12).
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
- **Open points:** none (2026-12-07): every question asked is answered and every
  proposal approved (items 20-29).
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

## D-113 — slopcc's semantic analysis: types, conversions, constants and layout (Stage 8 #14c)

*Numbers D-100 to D-112 are allocated to other branches; this entry is D-113 on purpose
and is not renumbered. The parser's decision is D-111. The block D-110 to D-139 was
reserved for the Stage 8 branches managed in this effort (D-110 #13 part 2, D-111 the
parser, D-112 the build sandbox, D-113 this sub-item, D-114 to D-116 SPAM repository
commands, the TLS library and repository publishing) and is no longer (2026-12-12): the
rest went to other work. The next compiler sub-item, 14d, takes D-140 from the managing
agent.*

- **Date:** 2026-12-07 · **Status:** agent decision (engineering design inside the
  owner's decisions of D-095: the C subset of Slopinux's sources, the GCC constructs they
  use, strict elsewhere; plain C17 without floating point in slopcc's own code).
- **Problem:** sub-item 14c must give every expression its type, insert the implicit
  conversions, evaluate constant expressions, lay out structs, unions and enums as the
  x86-64 System V ABI (and GCC) do, connect redeclarations and check the constraints of
  C17 6.5-6.9, on hostile input, without undefined behaviour in slopcc, and in a form the
  code generator (14d) and the trap-on-undefined-behaviour instrumentation (14k) can use.
- **Options considered:** a separate typed tree built from the syntax tree (two trees
  to keep consistent; rejected) against annotating the parser's tree in place (chosen);
  rewriting operands to their converted types (14k would lose the types before the
  conversion; rejected) against explicit conversion nodes (chosen); computing constant
  values with the host's arithmetic (undefined on overflow, and slopcc must compile
  itself) against a 128-bit integer type with defined results (chosen); converting
  floating constants with floating point (not allowed in slopcc's code, and not exact)
  against exact integer arithmetic on the spelling (chosen); reporting overflow in every
  constant subexpression (GCC warns; the standard requires a diagnostic only where a
  constant expression is required) against reporting it where a constant is required
  (chosen).
- **Choice:**
  - The tree is annotated in place (`slopcc/sema.h`): every expression node gets its type
    (`ety`, qualified for an lvalue), an lvalue flag and a constant class; implicit
    conversions are `N_CONV` nodes above the operand with a reason (decay, function, null,
    pointer, promote, arith, assign, default-arg); casts stay `N_CAST`. Lvalue conversion
    is not a node. Compound assignments record their computation type.
  - Constants: `CK_INT` (integer constant expression, C17 6.6p6) with its value as
    128-bit two's complement in the type's width (`cint.c`: every operation defined,
    signed overflow, division by zero and bad shifts returned as codes), `CK_ARITH`
    (arithmetic constant expression, floating value left to 14e), address constants
    recognised by form when a static initializer needs one. An evaluation error is kept
    on the node and reported where a constant expression is required (array sizes,
    bit-field widths, enumerators, case labels, `_Static_assert`, `_Alignas`, static
    initializers); elsewhere the expression is evaluated at run time. A floating constant
    cast to an integer type is converted exactly from its spelling (`sfloat.c`): rounded
    to the type's significand (24, 53, 64 bits; to nearest, ties to even) by digit
    comparisons, then truncated.
  - Layout when the definition completes (the `N_TAGDEF` item): System V rules for
    alignment and padding, bit-fields placed at the next free bit unless they would
    cross a boundary of their type's alignment (unnamed ones do not raise the alignment,
    zero-width ones pad to the next boundary), flexible array members, anonymous members,
    `packed`, `aligned`, `_Alignas`; enums are `unsigned int` unless a value is negative
    (GCC's choice). Each tag keeps a sorted index of every member reachable by name.
  - Declarations: linkage by C17 6.2.2 with the parser's scope information (`prior` in
    the same scope, `hidden` visible from outside) and, for hidden ones, the identifier's
    latest declaration with linkage; the first declaration is the entity (definition
    seen, used, latest declaration with the composite type); tentative definitions are
    completed at the end of the translation unit. Initializers are flattened into
    (offset, type, expression) elements with a frame stack for designators and brace
    elision.
  - Functions without a prototype (the owner's answer of 2026-12-06: `()` declarations
    and old-style definitions are accepted fully): a call through a type without a
    prototype applies the default argument promotions to every argument and does not
    check their number (6.5.2.2p6); a prototype and a type without one are compatible
    when the prototype has no `...` and every parameter type is unchanged by the
    promotions (6.7.6.3p15, second sentence: a `()` declarator that is not part of a
    definition). The type of a definition without a prototype (an identifier list, or
    `()`, an empty one; marked `type->fndef`) keeps its parameters for compatibility
    everywhere, as the text reads (owner, 2026-12-07, D-095 item 20; GCC treats it as
    `()`): a prototype compared with it, in a redeclaration in either order, a pointer
    conversion, a comparison or an argument, needs as many parameters, each compatible
    with the promoted type of the definition's (third sentence). That sentence does not
    mention `...`, and `...` is no parameter, so `int f(int, ...)` and `int f(a) int a;
    {...}` are compatible in both orders (D-095 item 21; GCC refuses the prototype after
    the definition). The composite of a prototype and a type without one is the
    prototype (6.2.7p3), so later calls are checked; of two types without one, the
    definition's. The definition keeps its own parameter list (`decl->deftype`) for its
    body. Over 18,000 generated combinations (`slopcc-sema-diff`'s function-form
    generator alone, 12 seeds), 263 now differ from GCC by item 20 and 20 by item 21,
    and no other one; in the suite's own 1,500 cases 20 and 1.
  - Qualifiers of an array type are its element type's (6.7.3p10): they are moved to
    the element type when a declared type is checked and whenever an array type is
    qualified (a member of array type of a const struct has const elements); an array
    type keeps them only where a typedef name shows them (`const A`, the written form
    for diagnostics), and compatibility of two array types compares the elements only.
  - Redeclarations (review of PR #122): every declaration of an entity must be
    compatible with the composite type of all earlier ones, hidden ones included
    (6.2.7p2, kept as the entity's `etype`, the type 14d emits); a declaration's own
    type takes in only what a visible earlier declaration says (6.2.7p4). A tentative
    definition is completed with the composite type as of the latest file-scope
    declaration (6.9.2p2; with what hidden earlier declarations said, as GCC does). The
    6.7.4p3 checks of a possible inline definition are recorded and reported at the end
    of the translation unit, only if no later declaration made it external (6.7.4p7).
  - Errors are located (`FILE:LINE`), analysis continues with an error type that
    suppresses follow-on reports, up to the 20-error limit. Where GCC accepts more than
    C17 and the sources do not need it, slopcc reports an error (docs/slopcc/README.md §9).
  - Bounds: recursion follows the parser's limits (statement nesting 512, tree and type
    depth 1024, 16,384 members or enumerators, 1024 parameters); `else if` chains and
    runs of labels are walked in loops; aggregate nesting is limited to 1024 levels when
    a tag is laid out; case values and member names are sorted, labels use an identifier
    slot, lists are appended at a kept tail, growable arrays double, designators use the
    member index, enumerators resume where evaluation stopped and a `_Generic` selection
    has at most 1024 associations (their types are compared pairwise), so no check is
    quadratic; `--dump-types`
    streams its text in 1 MiB pieces. Every input-controlled sequence is tested with
    200,000 items (or the parser's limit where it is lower).
  - Output: `slopcc -fsyntax-only` (analysis, no output) and `slopcc --dump-types` (the
    analysed tree as text, `slopcc/tdump.c`), the oracle of the case tests.
- **The owner's answers (2026-12-07, D-095 items 20-22)** to the questions of the review
  of PR #122: 1 (b), rejected as the text reads; 2 (b), accepted in both orders; 3 (a),
  accepted, C17 is the reference. The questions as they were asked:
  1. **Old-style definitions and compatibility.** `int f(a) short a; { return a; }` then
     `int (*p)(double) = f;`: (a) accepted, as GCC and slopcc do now (the parameters of an
     old-style definition are not part of the function's type); (b) rejected, as the
     rule of 6.7.6.3p15 for "a function definition that contains an identifier list"
     reads (`double` is not compatible with the promoted `short`, `int`).
  2. **A prototype with `...` against an old-style definition.** `int f(int, ...);` before
     `int f(a) int a; { return a; }` is accepted, the same prototype after the definition
     is refused: (a) GCC's order-dependent answer, as now; (b) accept in both orders, as
     the text of 6.7.6.3p15 gives (its rule for a definition does not mention `...`);
     (c) reject in both orders.
  3. **What GCC `-pedantic-errors` refuses although C17 makes it no constraint:** a cast
     between a function pointer and `void *` (`(void *)f`, `(void (*)(void))p`), `const F
     f;` for a function type `F` (`typedef int F(void);`), `void main(void)`, a
     `_Noreturn` function that can return: (a) accept, as now; (b) reject like GCC.
- **Second review round (2026-12-12, PR #122):** two findings of the maintainer's review
  are fixed. (1) The error of a constant evaluation (`cerr`: overflow, division by
  zero, a bad shift, a floating constant cast out of range, a comma operator) is passed
  on by every conversion and operator from the operands that are evaluated, whatever the
  constant class of the result, and checked for arithmetic constant expressions too:
  `static double x = 1 / 0;` and `static double y = 1.0 + 1 / 0;` are errors. With that,
  a comma operator with arithmetic constant operands has the class of its right operand
  and `CE_COMMA`, so `static double d = 1 ? 2.0 : (0, 3.0);` is valid (6.6p3; GCC
  agrees; it was refused before). (2) A null pointer constant is an integer constant
  expression with the value 0, cast at most once to `void *` (6.3.2.3p3):
  `(void *)(void *)0` is a null pointer value only. The agent's readings, which GCC
  shares: `(void *const)0` is a null pointer constant (6.5.4p5: a cast's type is
  unqualified), `(const void *)0` is not (its type is not `void *`).
  **The agent's choice, awaiting the owners:** an operand with an evaluation error that
  is evaluated or not depending on a floating condition (`static int u = 0.0 && 1 / 0;`,
  `static double v = 1.0 ? 1.0 : 1 / 0;`) cannot be decided in 14c, which does not
  compute floating values. slopcc refuses such a required constant expression as "not
  supported yet" (`CE_UNDECIDED`). Alternatives: (a) accept it, which also accepts the
  invalid `static int w = 1.0 && 1 / 0;` (the behaviour before this round); (b) report
  the operand's error, which rejects valid C that GCC accepts; (c) decide the
  zero-ness of the simplest floating conditions (a floating constant from its digits)
  now and refuse the rest. 14e, which computes floating values, is to decide all of
  them.
- **Second review round, after the merge of the final 14b branch (2026-12-12, PR
  #122):** (1) A static assertion as a `for` statement's declaration (an
  `N_STATIC_ASSERT` as the `for`'s `a` operand, new in 14b's review round) is checked
  like every other static assertion: `for (_Static_assert(0, "false"); 0; ) {}` is an
  error, as are a non-constant, floating or erroneous condition there; it was accepted
  unchecked. The rest of 6.8.5p3 was diagnosed, as GCC does, for the declaration's
  specifiers and declarators only (corrected in the next entry: a tag or enumeration
  constant inside one of its expressions, or inside a static assertion there, was
  accepted): `static`, `extern`, `typedef`, `_Thread_local`, a function declaration, a
  new struct, union or enum tag (`struct S *p`, `struct S;`, `enum E { A } e`) and
  enumeration constants are errors; `auto`, `register`, a struct without a tag and a tag declared before are
  accepted (a tag and an enumeration constant are identifiers, 6.2.1p1, so declaring one
  violates the paragraph; nothing in it or its footnote changes that). (2) A floating
  constant converted implicitly to an integer type in a required constant expression is
  range-checked as a cast of one was (6.3.1.4p1, 6.6p4): `static int i = 1e300;`,
  `static unsigned u = -1.0;` and `{ 1, 1e300 }` for an `int[2]` are errors, as GCC
  makes them; `_Bool` has no range (6.3.1.2: `static _Bool b = 1e300;` stays valid;
  a bit-field's own width was not checked, and a cast to `_Bool` of a constant of
  10^40 or more was refused: both corrected in the next entry).
  The check takes a floating constant under any unary `+` and `-` (also in a cast, so
  `(int)-1e300` is now an error too), computed exactly from its digits; the boundaries
  are exact (`-0x1p63` fits `long`, `0x1p63` does not). Such an implicit conversion stays
  an arithmetic constant, not an integer constant expression (6.6p6 allows a floating
  constant only as a cast's immediate operand). In an argument, a `return`, an
  assignment or an automatic initializer no constant expression is required, so nothing
  is reported (GCC warns only); the conversion is undefined when evaluated (14k).
  **The agent's choice, awaiting the owners:** a conversion to an integer type of a
  floating expression other than such a constant (`static int i = 1e300 + 0;`,
  `(double)1e300`, `1 ? 1e300 : 0`) needs floating evaluation and is accepted unchecked
  until 14e (GCC rejects these three). Alternatives: (a) refuse every such required
  conversion as "not supported yet", which also refuses valid ones such as `static int
  j = 1.5 * 2;`; (b) evaluate the simplest forms now. **Open owners' questions:** the
  floating-condition choice above (`CE_UNDECIDED`), and whether a generic selection
  whose result is a null pointer constant is one itself: slopcc takes `_Generic(1, int:
  0)` as an integer constant expression of value 0, so as a null pointer constant, but
  not `_Generic(1, int: (void *)0)` (6.3.2.3p3 names only a cast to `void *`; 6.5.1.1p3
  gives a generic selection the type and value of its result, not the property), so
  `f == _Generic(1, int: (void *)0)` with a function `f` is refused; GCC accepts it.
- **Third review round (2026-12-12, PR #122, independent review of the second):** (1)
  6.8.5p3 now covers everything the declaration of a `for` statement declares, also
  inside its expressions and inside a static assertion there: `for
  (_Static_assert(sizeof(struct T { int x; }) == 4, ""); ;)`, `for (int i =
  sizeof(struct U { int a; }); ;)` and the same with `sizeof(enum { Q })` are errors,
  as in GCC. The reviewer's suggestion, to report everything the `for`'s scope gained,
  was checked against the code and not taken as it stood: the scope also holds what
  the second and third clauses declare, and 6.8.5p3 covers only the declaration (GCC
  agrees: `for (; sizeof(struct X { int a; }); )` and a tag in an expression as the
  first clause are valid). So the parser records the scope's bindings as they stand
  after a declaration clause (`struct scope`'s `for_decl`; bindings are only
  prepended), and 14c reports each tag, and each enum without a tag, found there, once
  and in source order; the direct form `for (struct V { int a; } *p = 0; ;)` keeps its
  one error, and the declarators' storage classes keep their own check. A tag in a
  prototype's parameters (`int (*fp)(struct P { int a; } *)`) is in prototype scope
  and allowed, as in GCC. (2) A floating constant in an initializer of a bit-field is
  range-checked against the bit-field's width and signedness (6.7.2.1p10, 6.3.1.4p1):
  `{ 7.0 }` for an `int b : 3` and `{ 2.0 }` for an `unsigned b : 1` are errors, as in
  GCC; `_Bool` bit-fields have no range. (3) A cast to `_Bool` of a floating constant
  too large for any integer type (10^40 or more, 2^130 or more in hexadecimal) is 1
  (6.3.1.2p1), no longer refused as out of range. (4) Chains of unary `+` and `-`
  (`- -2147483648.0`, `+-1.0` for `unsigned`) are tested. **The agent's choice,
  awaiting the owners:** a conditional operator in an address constant is refused
  (`int a[2]; static int *p = 1 ? a : 0;`, `0 ? &x : &y`): 6.6p9 lists the operators an
  address constant may be made with, and `?:` is not among them; GCC accepts it (6.6p10
  lets an implementation accept other forms). This behaviour predates the round; it is
  now pinned by a constraint case and listed in docs/slopcc/README.md §9 ("Stricter
  than GCC"). The alternative is to accept a `?:` whose condition is an integer
  constant and whose selected operand is an address constant.
- **Fourth review round (2026-12-12, PR #122, from the independent review of 14d, PR
  #185, finding P1-1):** a braced list for a subobject did not override what earlier
  initializers had put inside it (`struct out s = { .in.y = 2, .in = { 7 } };` left
  `s.in.y` 2; `int a[2][2] = { [0][1] = 4, [0] = { 1 } };` left `a[0][1]` 4): the
  flattened initializer only appended elements, and "a later element overrides an
  earlier one for the same subobject" could not say that a braced list zeroes the
  members it does not list (6.7.9p19-21). The reviewer's analysis is right; the
  reviewer's suggestion (drop the earlier elements inside the subobject) is right for
  structs and arrays but not enough: GCC (and 6.7.2.1p16, one member of a union holds
  a value) also drops what an earlier designator initialized through another member of
  a union, also where the bytes do not overlap (`union { struct { int a, b; } s;
  struct { int x, y; } t; } u = { .s.a = 1, .t.y = 2 };` has `t.x` 0), and bit-fields
  in one byte are separate subobjects (overlap counts bits, not bytes). Now every
  initializer of a subobject drops the earlier elements inside it, and selecting
  another member of a union drops what was initialized through the old member. A later
  scalar keeps its siblings (`{ .in = { 1, 2, 3 }, .in.y = 5 }` is 1, 5, 3). Brace
  elision initializes members one by one (`{ .in.y = 2, .in = 7 }` keeps `y` 2). All of
  this is compared with GCC byte for byte (`slopcc-sema-diff`, 1,200 generated static
  objects; tests/slopcc/sema/init-override). The elements are indexed by bit range in
  an AVL tree, so an override is a logarithmic search, whatever the order of the
  designators. **The agent's choices, awaiting the owners:** (1) an overridden
  initializer is dropped and never evaluated (`int a[1] = { [0] = f(1), [0] = 2 };`
  does not call `f`). The footnote to 6.7.9p23 leaves it unspecified whether it is
  evaluated; GCC does not evaluate it either. (2) An earlier struct or union *value*
  stays when a later designator initializes part of it (`struct out o = { .in = t,
  .in.y = 9 };` keeps `t.x` and `t.z`). The only justification is the agent's memory
  of the committee's answer to DR 413, which is unverified: the DR's text was not
  checked, so nothing is claimed about what it says. GCC instead drops the whole value
  (`o.in` is 0, 9, 0); `tests/slopcc/sema/init-override` pins slopcc's behaviour
  (`o1`, `h1`, `h3`, `b1`), and README §9 lists it among the differences from GCC. This predates the round; only automatic
  objects take such values. (3) A braced list or string inside such a value has to zero
  its subobject without zeroing the rest of the value. That is a new kind of element in
  the flattened initializer: an element whose `expr` is NULL zeroes its subobject (`struct b
  b1 = { .a = av, .a.in = { 7 } };` gives `av`, `zero-fill struct in`, `7`). It occurs
  only in objects of automatic storage duration, and only in this case. **This changes
  the interface to the code generator:** 14d's `lower_auto_init` (and anything else
  that walks `decl->elems` of an automatic object) must zero the subobject's
  `cg_size(e->type)` bytes for such an element instead of dereferencing `expr`; 14d's
  `data_object` never sees one, because static objects take no struct or union values.
  The alternative would follow GCC: drop the value, and then no new element is needed.
  It would change behaviour (2) as well.
- **Fifth review round (2026-12-12, PR #122, a bug found in the fourth):** an array
  designator whose expression held a compound literal deep enough to grow the
  initializer frame stack lost its index. `designate()` kept a pointer to the
  designated frame across the analysis of the expression. That analysis reenters
  `check_initializer` for the compound literal, and its pushes can move the stack, so
  the index was written into the old copy, and the next positional item went to the
  wrong element (`int a[10] = { [sizeof((char[1]…[1]){…}) + 3] = 1, 2 };` with 20
  levels put the `2` at index 1, GCC at 5; one element further on, a valid initializer
  was refused as having excess elements). The arena frees nothing, so the old copy stays
  valid memory: a wrong result, never a write into freed memory. Neither UBSan nor any
  other tool of the project could catch it: UBSan does not check heap lifetimes, and
  the project has no sanitizer that does (there is no AddressSanitizer build, and with
  memory that is never freed it would not report this either). Only the differential
  tests can. Fixed by fetching the frame again after the expression. Every pointer into
  a growable buffer kept across a call that can grow the buffer was audited (frames,
  switch cases and entities in the analysis; the parser's lookahead is a fixed array;
  include directories, macro bodies, string pieces, splices, the identifier table and
  output buffers in the preprocessor): the other users of the frame stack fetch it
  after their last call that can push, and every other buffer is filled before
  anything points into it, or is only read after the copy. `push()` documents the
  rule. Tests: `tests/slopcc/sema/init-frames` (the stack grown from 16 to 32, 64 and
  128 frames inside designators), and `slopcc-sema-diff` now generates array
  designators whose index expressions analyse compound literals nested up to 100
  levels, or of struct types with initializers of their own, followed by positional
  items, all compared with GCC's object bytes. The element interface is unchanged.
- **Three differences from GCC found by `slopcc-sema-fuzz` (2026-12-19):** (1) `char
  b[1 ? 32 : (char)1e3];` at file scope is valid and has 32 elements. 6.6p6 allows the
  operand (a floating constant that is a cast's immediate operand), 6.6p4 constrains the
  value of the constant expression, and the operand has none: it is not evaluated
  (6.5.15p4), the rules of evaluation are the ordinary ones (6.6p11), and footnote 118
  calls `2 || 1 / 0` "a valid integer constant expression with value one". GCC 16.2.1
  accepts `1 ? 32 : 1 / 0` there and refuses only the floating form ("variably modified
  at file scope"). No choice is left; slopcc's behaviour is unchanged. (2) **The agent's
  choice, awaiting the owners:** `int v = (+((int)-1 << 127));` is refused. A shift by the
  width or more is undefined (6.5.7p3), so the expression has no value 6.6p4 could accept.
  GCC refuses `1 << 127` as an initializer, but under a unary `+`, `-` or `~` it folds it
  with a warning, as 6.6p10 permits. The alternative is to fold it as GCC does, which
  gives undefined behaviour a value. (3) **The agent's choice, awaiting the owners:**
  `enum { A = (0x7fffffffffffffff * 0x7fffffffffffffff) ? 1 : 2 };` is refused. The
  condition is evaluated and overflows, which is undefined (6.5p5), so again there is no
  value for 6.6p4. GCC refuses an evaluated overflow as an operand of `!=`, `!`, `&&`, a
  cast or unary `+`, but folds it with a warning as the condition of `?:`. The
  alternative is to accept it there as GCC does. All three forms are in
  `tests/slopcc/sema/gcc-differences.cases`.
- **Why:** annotating the existing tree is the smallest design and keeps every node's
  location; conversion nodes keep the operand types 14k needs; defined 128-bit arithmetic
  is exact for every integer type including `__int128` and cannot itself misbehave;
  layout at definition time cannot recurse; GCC is the reference for everything the ABI
  leaves to the implementation, and the differential tests compare with it.
- **Consequences:** 14d gets a fully typed tree with conversions, constant values,
  member offsets, bit-field positions and flattened initializers. Floating values of
  constant expressions are computed in 14e. `make check` gains `slopcc-sema-test`,
  `slopcc-sema`, `slopcc-sema-diff` and `slopcc-sema-fuzz`.

## D-140 — slopcc's code generation for integer and pointer code (Stage 8 #14d)

*The number was given by the managing agent (the block D-110 to D-139 is no longer
reserved for the compiler; D-113 explains).*

- **Date:** 2026-12-12 · **Status:** agent decision (engineering design inside the
  owner's decisions of D-095: x86-64 AT&T assembly text, the System V ABI, a static
  non-PIE `ET_EXEC` link, plain C17 without floating point in slopcc's own code); the
  numbered choices below await the owners.
- **Problem:** sub-item 14d must turn the analysed tree of 14c into assembly that GNU
  `as` assembles and that links and runs with GCC-compiled code and sloplibc, for all
  of C17's integer and pointer code, correctly at any nesting depth and frame size,
  without crashing on any program the analysis accepts (undefined behaviour included),
  in bounded memory, and leave room for floating point (14e), the rest of the ABI
  (14f), an assembler of its own (14g), trap instrumentation (14k), optimisation (14l)
  and self-hosting (14m).
- **Options considered:** generating assembly straight from the tree (no place for
  14k's checks or 14l's transformations; rejected) against an IR (chosen); an SSA IR
  (phi nodes and their removal before any optimisation exists; rejected for now)
  against a three-address IR on virtual registers that may be assigned more than once
  (chosen; 14l can build SSA from it); a register allocator now (correctness first;
  rejected, 14l) against a home in the frame for every virtual register (chosen); one
  pass that writes as it goes (a refusal late in the file leaves partial output) against
  two passes, the first only collecting errors (chosen).
- **Choice:**
  - Pipeline: analysed tree → IR, one function at a time, in its own capped arena,
    checked by `ir_check` → x86-64 AT&T text → the output file; static data from
    initializer pieces in `.byte`/`.zero`/`.quad`. Details: README §10.
  - IR: `i32` and `i64` virtual registers holding canonical values (narrow types
    extended by their signedness, `_Bool` 0 or 1); explicit extension and truncation;
    memory through frame slots, symbols or an address register plus an offset; branches
    for `&&`, `||` and conditions; a `switch` by binary search over sorted cases.
  - Back end: every IR instruction loads its operands into scratch registers and stores
    its result to the vreg's home; `%rbp` frames aligned to 16; no other callee-saved
    register used; `%rip`-relative symbols, `call sym`, `call *%r11`.
  - Calling convention: System V for scalars, more than six arguments on the stack,
    `%rsp` aligned to 16 at every call; small integers and `_Bool` extended to 32 bits
    when passed and extended again from their declared width when received or
    returned.
  - The contract with the assembler is README §10 "What slopcc emits": one spelling per
    instruction, explicit size suffixes, no macros, no conditionals, no CFI, no symbol
    arithmetic beyond `symbol±N`, `.note.GNU-stack` at the end.
  - Refused with "not supported yet" and the sub-item: README §10 "The border".
  - Tests: README §10 "Tests"; `make check` runs `slopcc-run-test`,
    `slopcc-codegen-test`, `slopcc-codegen-fuzz` (10,000 programs) and
    `slopcc-codegen-sources`.
- **The agent's choices, awaiting the owners** (each built in its most conservative
  reading, with its alternatives; none blocks 14e or 14f):
  1. **The driver.** `-S` writes `BASE.s` in the current directory (GCC's convention);
     `-o -` writes a file named `-` (GCC writes standard output); `-c` and linking are
     refused with a usage error naming `slopas`/`slopld` (14g, 14h) (`-c` until
     2026-12-19: it runs `slopas` since the owners' decision in D-145 choice 2). The output is
     opened only when its first byte is written, after the first pass has found every
     refusal, error and limit, so a program that fails to compile neither creates,
     truncates nor removes anything. A failed write (a full disk, a closed pipe) leaves:
     a regular file this run created removed (only while its name is still that file),
     an existing regular file empty (it was truncated when opened), a device or pipe
     with what was written before the failure; status 1 and a "cannot write" message.
     Alternatives: (a) as now; (b) let `-c` run the host's GNU `as` until `slopas`
     exists (an external tool that a Slopinux system would not have; it would also blur
     criterion 12's "slopcc's tools only"); (c) `-S` without `-o` writes to standard
     output; (d) `-o -` writes to standard output, as GCC does; (e) write a temporary
     file next to the output and rename it at the end, so that a write error keeps an
     existing file whole (but a symbolic link would be replaced by a file, and the
     file's owner and mode would be lost).
  2. **An output file that is the input file** (by name or as another name of the same
     file) is refused in every mode, `-E`, `--dump-tree` and `--dump-types` included
     (before 14d, `slopcc -E -o x.c x.c` overwrote the source). Alternatives: (a) as
     now; (b) refuse only the same name; (c) allow it, as GCC does.
  3. **Structure copies never call `memcpy`.** Whole-structure assignment and
     initialization from a structure value use `rep movsb`, zeroing uses `rep stosb`,
     so slopcc's output calls no function the source does not call. Alternatives:
     (a) as now; (b) call `memcpy`/`memset` above some size, as GCC does (sloplibc
     provides them, AGENTS.md §3); (c) unrolled moves for small sizes and `rep` above.
  4. **`%al` is set to 0 for calls through a function type without a prototype**
     (`movl $0, %eax`), the number of vector registers a variadic callee would read.
     Calling a variadic function that way is undefined (C17 6.5.2.2p6), so this is
     only defensive. Alternatives: (a) as now; (b) set it for no call (GCC sets it for
     unprototyped calls too); (c) set it for every call.
  5. **Narrow arguments are extended to 32 bits on both sides**: slopcc extends
     `char`, `short` and `_Bool` arguments it passes (the de-facto convention GCC
     follows and Clang relies on) and does not rely on it when receiving. Alternatives:
     (a) as now; (b) the ABI's minimum (pass the low bits, trust nothing).
  6. **C99 inline definitions are not emitted** (external linkage, all file-scope
     declarations `inline`, none `extern`; C17 6.7.4p7): another translation unit must
     provide the external definition, as with GCC `-std=c17`. A block-scope `extern`
     declaration does not make the definition external (6.7.4p7 counts file-scope
     declarations only); GCC 16 emits the function when such a declaration comes
     before the definition (`tests/slopcc/test_codegen.py`, "choices"). Alternatives:
     (a) as now; (b) emit them as local functions; (c) count block-scope declarations
     as GCC does.
  7. **Automatic objects aligned to more than 16 bytes are refused**, declared ones and
     compound literals alike (the frame is aligned to 16; no source asks for more). Alternatives: (a) as now; (b) realign the
     frame in such functions (`andq $-N, %rsp` after the frame pointer).
  8. **`_Thread_local` objects were refused** until 2026-12-19, when no Slopinux source
     used them. The owners' decision in D-200 replaces this choice: items 23 to 27
     below.
  9. **Functions get no `.size` and no alignment directive**: `.size f, .-f` needs
     symbol arithmetic and `.p2align` needs NOP fill in the assembler (14g), and
     neither changes what a program does (symbol sizes matter to debuggers and
     `nm -S` only). Alternatives: (a) as now; (b) emit both and require them of
     `slopas`.
  10. **String literals are not merged**: each is its own `.Lstr` object in `.rodata`
      (C17 6.4.5p7 allows either). Alternatives: (a) as now; (b) merge identical
      literals within a translation unit; (c) GCC's mergeable string sections, which
      the assembler and linker would have to support.
  11. **Limits** (README §10 "Limits"): 256 MiB of IR per function, 2^24 virtual
      registers and a 2^30-byte frame per function, 2^31 bytes per initializer run or
      string literal; each a located error. Alternatives: (a) as now; (b) larger limits
      with 64-bit displacements (`movabsq` address arithmetic) for frames above 2^31.
  12. **A static initializer that overwrites part of an address constant is refused**
      (ELF has no relocation for part of an address). Alternatives: (a) as now; (b)
      accept it when the result can be computed (never, in general). Since 14c's fix of
      overriding initializers (fourth 14c round, merged in `2d3998bf`) no program
      reaches it: a static object's elements never overlap, and the old example
      `union { int *p; char c[8]; } v = { .p = &x, .c[1] = 2 };` now drops `.p` when
      `.c` is chosen, as GCC does (`tests/slopcc/run/overrides.c.in`); the check stays
      as a guard.
  13. **Order of evaluation** (unspecified in C, C17 6.5p3; visible to programs with
      side effects in more than one operand): call arguments left to right after the
      function designator; simple and structure assignment evaluate the right operand
      before the left; compound assignment and `++`/`--` evaluate (and load) the left
      operand before the right. Alternatives: (a) as now; (b) arguments right to left,
      as GCC often does; (c) left operand first everywhere.
  14. **Tentative definitions are ordinary `.bss` definitions** (local or global), never
      COMMON symbols (GCC's `-fno-common`, its default since GCC 10): two units that
      both have `int x;` fail to link. Alternatives: (a) as now; (b) `.comm` symbols,
      which the assembler and linker (14g, 14h) would then have to support.
      *Corrected 2026-12-19 (maintainer's review):* an object, tentative or initialized,
      gets the strictest alignment that any of its declarations in the translation unit
      asks for (C17 6.7.5p6-p7), as with GCC: also a declaration between others, after
      the definition, or a block-scope `extern` one. Before, only the first and the
      latest file-scope declaration counted, so `extern int x; _Alignas(64) int x;
      extern int x;` lost its 64.
  15. **Every `static` function is emitted, used or not, `static inline` ones
      included** (GCC drops unused `static inline` functions even at `-O0`): an unused
      `static inline` function that calls something undefined makes the link fail
      (such a program is invalid, C17 6.9p5; no Slopinux source does it, but every
      unit including `sys/socket.h` carries the `slop_cmsg_*` functions). Alternatives:
      (a) as now; (b) emit a `static` function only when it is referenced (from code,
      an initializer or another emitted function).
  16. **Bit-fields are accessed in exactly the bytes that hold them** (1 to 5); a unit
      of 3 or 5 bytes is two accesses (2 + 1, 4 + 1 bytes), `volatile` bit-fields
      included, where GCC accesses the declared type's width. What is an access to a
      volatile object is implementation-defined (C17 6.7.3p8). Alternatives: (a) as now;
      (b) the declared type's width where the structure's layout allows it, as GCC.
  17. **Accesses to volatile objects** (implementation-defined, C17 6.7.3p8; compared
      with GCC 16 `-O0`): volatile structures are copied and zeroed with `rep movsb` /
      `rep stosb` (byte accesses; GCC uses 8- and 4-byte moves); the value of an
      assignment to a volatile scalar is the value stored, not read again (as GCC); the
      value of an assignment to a volatile structure is read again from it (`(vs =
      vt).b` reads `vs.b`; GCC uses its own copy); a volatile scalar as an expression
      statement (`v;`) is read, a volatile structure (`vs;`) is not (both as GCC).
      Alternatives: (a) as now; (b) copies of volatile structures in the widest
      aligned accesses, and no second read after a structure assignment, as GCC.
  18. **Sections**: a `const` object goes to `.rodata` even when all its bytes are zero
      (`.zero N`); any other object whose bytes are all zero, explicitly initialized or
      not, goes to `.bss`, `const volatile` ones included; other objects go to `.data`,
      `const volatile` ones included; only the object's own top-level qualifiers count
      (a `const` structure with a `volatile` member goes to `.rodata`, as with GCC).
      Alternatives: (a) as now; (b) GCC 16's placement, which puts `const volatile`
      objects in `.rodata` like every other `const` one.
  19. **Block-scope static objects, string literals and file-scope compound literals
      have `.L` names**, which the assembler keeps out of the symbol table (GCC names
      block-scope statics `x.0`, local symbols that `nm` and debuggers see).
      Alternatives: (a) as now; (b) local symbols named after the object.
  20. **An automatic aggregate with an initializer is zeroed whole with `rep stosb`
      before its elements are stored**, even when every byte is initialized.
      Alternatives: (a) as now; (b) zero only the bytes no element covers (gaps,
      padding, the tail), as GCC.
  21. **`__func__` exists only in functions that use it** (C17 6.4.2.2 declares it in
      every function; no program can tell the difference). Alternatives: (a) as now;
      (b) emit it for every function.
  22. **Floating and `__int128` types where no such value is computed**: pointers to
      them (arithmetic and differences included), copies of structures holding them
      through pointers, `sizeof`/`_Alignof` and zero-initialized static objects are
      compiled; an automatic object holding such a value at any depth (declared or a
      compound literal; also an otherwise integer structure with a `double` member) is
      refused like the values themselves ("floating-point code" for 14e, "`__int128`
      arithmetic" for 14f), so that 14e and 14f lay out their frame slots. 14e and 14f
      lift these refusals in `cg_auto_object()` (`cgen.c`). Alternatives: (a) as now;
      (b) also refuse every use of such types (pointers, copies), which no correct code
      needs; (c) accept automatic objects too, sized and aligned by type (correct
      already, as 14d did before the review).

  Items 13 to 22 were added after the first independent review of 14d, which found
  them in the code; their behaviour was not changed, only checked against C17 and GCC
  and pinned by tests (`tests/slopcc/test_codegen.py`, "choices", and the refusal
  cases), except item 22, which refuses automatic objects that 14d had compiled.
- **Why:** an IR with canonical values makes every C conversion explicit and gives 14k
  and 14l a place to work; homes for every value make the code correct at any depth
  without a register allocator; two passes guarantee no partial output; GCC is the oracle
  for everything the ABI leaves open, and the tests compare with it in both directions.
- **Consequences:** slopcc compiles 89 of the 314 real-source runs as they are (2026-12-13, after the merge with `main`); the
  others wait for 14e and 14f (README §10 "Real sources"). The generated code is large
  and slow (a load and a store around every IR operation, every value through memory), which
  14l is to improve and measure. The assembler (14g) must accept exactly README §10
  "What slopcc emits".
- **The agent's choices for the thread features (D-200), awaiting the owners** (the
  owners decided the local-exec model and which features; items 24 to 27 are the details
  left open, each built in its most conservative reading):
  23. *Not a choice, decided by the owners (2026-12-16, D-200 owner decision 1); the number
      is kept.* **Every thread-local object is accessed with the local-exec model**, static
      or external, so also one defined in another translation unit (`%fs:x@tpoff`,
      `R_X86_64_TPOFF32`). Nothing of it is open. For comparison: GCC's non-PIC code uses
      the initial-exec model (`x@gottpoff(%rip)`) for an object it sees only declared, so
      the two outputs differ there; both are right in a static executable, the only kind
      Slopinux links.
  24. **Thread-local objects go to `.tdata` or, without nonzero contents, to `.tbss`**,
      `const` or not, and a tentative-looking definition is an ordinary one there, never a
      COMMON symbol. They are written `.type x, @object` as GCC writes them; the assembler
      makes the symbol `STT_TLS` because of the section's flag `T`. A block-scope one has a
      `.Ls` name like a block-scope static (item 19), but because the relocation names the
      symbol, the assembler keeps that `.L` name in the symbol table. Alternatives: (a) as
      now; (b) a name without `.L`.
  25. **An `=` to an atomic object is `xchg` with memory**, which needs no `lock` prefix and
      orders the store before every later load; a read is an ordinary `mov`. C17 6.2.6.1p9
      makes both sequentially consistent. GCC 16 does the same at `-O2`. Alternatives: (a) as now;
      (b) `mov` followed by `mfence`.
  26. **The initializer of an automatic atomic object is stored with `mov`**: C17 7.17.2.1p2
      says that initialization is not atomic, and GCC does the same. Alternatives: (a) as
      now; (b) `xchg` there too.
  27. **A structure with atomic members is copied like any other** (`rep movsb`), not
      atomically and not member by member: its own type is not atomic, and C17 6.2.6.1p9
      covers only accesses to objects of atomic type. The copy races (5.1.2.4p25) with
      another thread that writes a member of the source, and with one that reads or writes
      a member of the destination, also when that thread's own access is atomic. C17 gives
      such a program no meaning with any compiler, but the effect differs: GCC 16.2.1 copies
      a 24-byte structure with moves of 8 bytes (`-O0`) or 16 and 8 (`-O2`), so a member
      happens to be moved by one instruction, while `rep movsb` promises nothing about the
      size of its accesses: another thread may see a member half copied. (Nobody has
      observed that here.) No source copies such a structure: the only one with an atomic
      member in sloplibc, `struct slop_file`, is never copied whole (searched 2026-12-19).
      Alternatives: (a) as now; (b) refuse to copy such a structure; (c) copy it member by
      member, each atomic member with one access of its width.

## D-141 — slopld, the static linker, and sloparc, the archiver (Stage 8 #14h)

*D-140 is 14d's (assigned by the managing agent); D-142 is the assembler's (14g).*

- **Date:** 2026-12-12 · **Status:** agent decision (engineering design inside the
  owner's decisions of D-095: an original static linker and a separate archiver command
  named `sloparc`, items 4, 13 and 23). Every choice below that the owners did not make
  is listed under "the agent's choices, awaiting the owners". Updated in the fix round
  after the independent review (2026-12-12): items 8, 10, 18, 20, 21 and 22 changed,
  items 23 to 35 added. Item 43 was added on 2026-12-19 after the maintainer's review.
  Items 36 to 42 were added on 2026-12-19 with thread-local
  storage (D-200), which changes item 17's list and item 14's
  `_GLOBAL_OFFSET_TABLE_` (item 41). Item 10's rescan condition was corrected for issue #224
  (2026-12-17).
- **Problem:** sub-item 14h must link the project's C programs without GNU ld and make
  its archives without GNU ar, so that 14i and 14j can build with slopcc's tools only.
  The output must pass the ELF audit (ARCHITECTURE.md §4.1) and behave like the
  GNU-linked binaries; the inputs (objects and archives) are untrusted.
- **Options considered:** a general linker (linker scripts, the GNU options, dynamic
  linking) against exactly what the build's links use, surveyed from the real link
  commands, with everything else refused by name (chosen: AGENTS.md §8 "keep it simple",
  and a feature nobody uses would be untested); C structs overlaid on the file bytes
  against field-by-field little-endian access with every offset checked (chosen: no
  misaligned or type-punned access, and every read can be bounds-checked first); a
  fixed layout against a configurable one (chosen: fixed).
- **Choice:** docs/slopcc/README.md §12 is the reference (survey, rules, layout,
  relocations, map, limits, tests). In short: `slopld [-static] [--wrap=SYMBOL]...
  [-Map=FILE] -o OUTPUT INPUT...` links ELF64 x86-64 `ET_REL` objects and archives
  into a static `ET_EXEC` with three page-aligned LOAD segments (R: headers and
  `.rodata`; RX: `.text`; RW: `.data` and `.bss`) and `PT_GNU_STACK` RW; the five
  relocation types of the build with overflow checks; GNU ld's archive rule; the gABI's
  symbol rules with weak and common symbols; a GNU-format link map for the audit.
  `sloparc rcs ARCHIVE OBJECT...` writes the System V / GNU format with symbol index and
  long-name table, deterministic. Both are plain C17 in `slopcc/` (they are commands of
  the compiler component), share one capped arena and `slopcc/elf.h` (ELF definitions
  written from the gABI and psABI; no system or kernel header).
- **The agent's choices, awaiting the owners** (each implemented in its most
  conservative reading; none blocks 14i):
  1. **Two separate binaries** `slopld` and `sloparc` in `slopcc/`. Alternatives: one
     multi-call binary (like slopbox) installed under several names; top-level
     directories `slopld/` and `sloparc/`.
  2. **Layout:** base address 0x400000 (GNU ld's for x86-64), three LOAD segments R
     (headers and `.rodata`), RX (`.text`), RW (`.data`, `.bss`), each starting on a page
     of its own in memory and in the file, so no page has two sets of permissions.
     Alternatives: GNU ld's default (`-z separate-code`: R headers, RX `.text`, R
     `.rodata`, RW), four segments; segments that share file pages (smaller files, as
     GNU ld does for RW); one RX segment for headers, code and constants (rejected:
     constants executable).
  3. **A `.bss`-only RW segment** has file size 0 and `p_offset` = address − 0x400000,
     which can lie past the end of the file (a segment with `p_filesz` 0 has no file
     bytes to load; `slopld-test`'s `bss-only` case runs such a program).
     Alternatives: pad the file up to that offset (larger files); place the segment
     at the next page after the file's end with a matching address. GNU ld puts such a
     segment at an address that is not page-aligned; Rosetta refuses to run those
     binaries (`slophello`), slopld's run there.
  4. **Mergeable sections are copied, not merged** (`.rodata.str1.*`, `.rodata.cst*`).
     Alternative: merge identical strings and constants as GNU ld does (smaller
     output, more code, and the relocation model must follow the merge).
  5. **Nothing is garbage-collected** (the build does not use `--gc-sections`).
  6. **`.comment` and `.note.gnu.property` are dropped**, listed in the map; no build ID,
     no `PT_GNU_PROPERTY`. Alternatives: keep a merged `.comment` and the property note
     as GNU ld does.
  7. **Debug sections are refused** (the build compiles without `-g`). Alternatives:
     drop them; copy them unallocated.
  8. **Stack:** `PT_GNU_STACK` is always RW; an object whose `.note.GNU-stack` asks for an
     executable stack is refused, one without the note is accepted. Alternatives: refuse
     a missing note too; follow GNU ld (a missing note may mean an executable stack).
     (A note with other flags is refused too: item 28.)
  9. **An undefined weak reference is an error**, like a strong one (the ELF audit
     allows no undefined symbol). Alternative: resolve it to 0, as the gABI allows for
     executables.
  10. **Archive rule:** GNU ld's without `--start-group`, as observed with GNU ld 2.47
      (changed in the fix round after the review found that GNU ld links a member for a
      common symbol): a member is linked when its archive's index names a symbol that at
      that moment is undefined and strongly referenced, or common while the member
      defines it strongly (in a section or absolute; a weak or common definition in the
      member does not link it); the index is scanned again only when linking a member
      adds a new undefined or common symbol to the linker's symbol table (GNU ld's
      undefs-list rule: a new strong undefined reference, a strong undefined reference
      upgrading a weak one, or a common definition of a name new to the table; a common
      symbol that only replaces an existing weak undefined reference does not start a
      pass, issue #224); earlier archives are not scanned again; weak references pull
      nothing. `slopld-test` runs each observed case against GNU ld (strong in `.data`,
      absolute, smaller, in a later archive, in a rescan, common, weak, weak then strong,
      and the common-after-weak-reference case with its reversed-order, no-reference,
      strong-undefined and new-common controls). The rescans examine only entries that
      can link a member (README §12), with the same result as scanning the whole index
      in each pass GNU ld starts. Alternatives: rescan every archive until nothing
      changes (`--start-group` semantics, or lld's order-independent rule), which could
      link members GNU ld would not; the earlier rule (commons pull nothing), simpler
      but unlike GNU ld.
  11. **An archive without a symbol index is refused.** Alternative: read every
      member's symbol table instead.
  12. **Options:** exactly `-static` (accepted, no effect), `-Map=FILE`/`-Map FILE`,
      `--wrap=SYMBOL`/`--wrap SYMBOL` and `-o OUTPUT`, which is required; any other
      option is a usage error. Alternatives: GNU ld's default output `a.out`; `-e` and
      other GNU options.
  13. **Entry point:** `_start`, which must be defined in a `.text` input section.
      Alternative: GNU ld's fallback (a warning and the start of `.text`).
  14. **No linker-defined symbols** (`__bss_start`, `_edata`, `_end`, `__ehdr_start`,
      `_GLOBAL_OFFSET_TABLE_`): no source uses them. Alternative: define GNU ld's set.
  15. **Visibility:** a hidden or internal reference or definition makes the global
      local in the output; protected is kept and resolved like default.
  16. **Output symbol table:** file symbols and local function, object and untyped
      symbols of each object, the hidden globals made local, then the globals; no
      section symbols. Alternatives: no symbol table (as `-s`); GNU ld's (with section
      symbols and its own symbols).
  17. **Section whitelist with exact flags:** `.text*` alloc+exec, `.rodata*` alloc
      (+merge, +strings), `.data*` alloc+write, `.bss*` NOBITS alloc+write; anything
      else refused by name. Alternative: place sections by flags, as GNU ld's default
      script does by name patterns.
  18. **Limits:** 4096 input files, 256 `--wrap` options, 65,536 objects, 1,000,000
      symbols per object, section alignment 65,536, 64 MiB per input file, addresses
      below 2 GiB, a 256 MiB arena, 20 errors (README §12 says why each is enough). An
      archive index costs up to 49 bytes per entry in the arena (16 to read it, up to 33
      for the bounded rescans), so an index of a few million entries reaches the arena
      limit. Alternatives: larger limits; no limits but the arena.
  19. **Relocation arithmetic modulo 2^64**, as GNU ld and lld compute it: a 32-bit
      field takes the 64-bit result read as unsigned (`R_X86_64_32`) or signed (the
      others). Alternative: exact (wider than 64-bit) arithmetic, which refuses for
      example `R_X86_64_32S` of an absolute symbol 0xffffffff80000000 with addend 0
      that GNU ld accepts (slopld's first version did this).
  20. **Diagnostics escape control bytes** (`\xNN`), usage messages too since the fix
      round; the link map writes names as they are (as GNU ld does). A diagnostic longer
      than 1023 bytes is cut and ends in `... [cut at 1023 of N bytes]` (before the fix
      round it was cut without a mark). Alternatives: escape in the map too; refuse
      names with control bytes; a buffer sized to the message (allocated, which the
      memory-limit diagnostic itself cannot rely on).
  21. **Files:** the output and the map are written only after a link without errors;
      an existing output is unlinked first (so a symlink is replaced, not followed); the
      output is created with mode 0777 less the umask; if the map cannot be written the
      output is removed. Writing is not atomic: the file is created under its final name
      and written in place. A failed write (full disk, file-size limit) is reported and
      the partial file removed; a failed removal is reported (since the fix round). If
      the tool is killed while writing, a partial file is left under the final name with
      the final mode (an executable that may be truncated). Alternatives: GNU ld's (it
      also unlinks first and writes in place); write to a temporary name in the same
      directory and rename it over the output, so the final name only ever holds a
      complete file.
  22. **`sloparc` does only `rcs` on a new archive:** an existing archive is an error
      (the Makefile removes it first); no other operation or modifier; every input must
      be an ELF64 x86-64 relocatable object with a distinct last path component; dates,
      uid and gid 0 and mode 644 (GNU ar's `D` mode). Alternatives: replace members of
      an existing archive as `ar r` does; accept any file as a member; real dates and
      owners (as `ar U`).

  Added in the fix round (the review listed items 23 to 31 and the changes to items 10
  and 20 as choices the code made without recording them; 32 to 35 are choices of the
  fix round itself):

  23. **`--wrap=S` given twice is an error.** Alternative: accept it, as GNU ld 2.47 does.
  24. **sloparc refuses to make an archive without members** ("no input files").
      Alternative: write `!<arch>\n` alone, as `ar rcsD e.a` does.
  25. **The output and the map may not be an input or each other** (new behaviour of the
      fix round): an output or map that names an input, by name or as another name of
      the same file (`./x.o`, `dir/../x.o`, a hard link, a symbolic link to it), and a map
      that names the output are refused before anything is written or unlinked. GNU ld
      refuses an output that is an input. Alternatives: compare names only; no check
      (before the fix round the input or the output was overwritten).
  26. **`STT_COMMON` (type 5) and weak common symbols are refused**; only `STT_OBJECT`
      commons (what GNU `as` writes) are accepted. Alternative: accept `STT_COMMON` and
      treat a weak common as GNU ld does.
  27. **An empty `.text` is an error** ("no code"), besides the entry-point rule.
      Alternative: rely on the entry point only.
  28. **`.note.GNU-stack` must have no flags at all.** An executable note is refused as
      "an executable stack is not supported"; since the fix round any other flag is
      refused naming it ("flags 0x1 are not supported (only none: a non-executable
      stack)"), no longer as an executable stack. Alternative: accept a note without the
      executable flag whatever its other flags.
  29. **A hidden global is written with its definition's `st_other`**, not the most
      constraining visibility seen; a symbol made local by a hidden reference keeps
      `STV_DEFAULT`. Alternative: write the most constraining visibility.
  30. **sloparc refuses symbol bindings other than local, global and weak** (new
      behaviour of the fix round; before, such symbols were left out of the index).
      Alternatives: index binding 10 (GNU_UNIQUE) as GNU ar does and leave the others
      out; index every non-local binding.
  31. **Names that start with `-` are options**, for slopld's inputs and sloparc's
      archive and inputs; there is no `--`. `./-x.o` works. Alternative: accept `--` to end
      the options.
  32. **A strong definition that replaces a common symbol gives the output symbol its
      own size and type**, also size 0 and no type; GNU ld 2.47 then keeps the common
      symbol's size and type (observed: a 1-byte definition without `.size` replacing
      `.comm foo,4,4`: slopld size 0 NOTYPE, GNU ld size 4 OBJECT; with `.size foo,1`
      both write 1). GNU ld also warns about the size and alignment change; slopld does
      not. Alternative: GNU ld's rule.
  33. **Empty output sections with a symbol get a section header** (since the fix round:
      `.rodata`, `.text` or `.data` that holds only a symbol, and `.bss` when common
      symbols exist, even of size 0); an empty `.data` placed past the end of the loaded
      bytes gets the offset of that end. Alternatives: make such symbols absolute;
      always write every output section header.
  34. **The bounded rescans' memory** (item 18): up to 33 bytes per index entry.
      Alternative: scan the whole index each pass (no memory, but passes × entries
      work).
  35. **No warnings**: slopld and sloparc print only errors (GNU ld warns, for example,
      about a common symbol replaced by a smaller definition). Alternative: warnings
      on standard error that do not change the exit status.

  Added 2026-12-19 with thread-local storage (D-200 says that the linker supports what
  Slopinux sources use and slopcc's local-exec code needs; README §12, "Thread-local
  storage"):

  36. **Exactly `R_X86_64_TPOFF32` and `R_X86_64_GOTTPOFF`,** the two types the build's
      objects contain. The 64-bit offset, the general-dynamic and local-dynamic types,
      the TLS descriptors and the APX form of `GOTTPOFF` are refused by name.
      Alternatives: relax general-dynamic and local-dynamic code to local-exec, as GNU
      ld does; accept `R_X86_64_TPOFF64` in data. One source does contain an
      `R_X86_64_DTPOFF64` in data (a table for `__tls_get_addr` in
      `tests/rust/optional-init.c`), but only `rustc` links that object, in the opt-in
      `rust-std-guest` (D-167), and no slopld suite of this branch or of 14i to 14m does.
      Alternative: accept that relocation in data as the symbol's offset in the segment
      plus the addend, as GNU ld resolves it in a static link.
  37. **`R_X86_64_GOTTPOFF` is always rewritten to local-exec, for a 64-bit `mov` or `add`
      to a register** and addend −4, with GNU ld's bytes (`add` becomes `lea`, or `add` with
      an immediate for `%rsp` and `%r12`). The build contains only `mov`; GNU `as` accepts
      no other instruction than these two. Everything else is refused, also the
      relocation in a section without code, as GNU ld does. Alternatives:
      only `mov`; a global offset table for what cannot be rewritten.
  38. **Sections:** only `.tdata*` (PROGBITS) and `.tbss*` (NOBITS) with exactly
      alloc+write+tls; no thread-local common symbols. Alternative: place every section
      with the tls flag, whatever its name, as item 17's alternative.
  39. **Place of the segment:** `.tdata` at the start of the writable LOAD segment, as GNU
      ld places it, `.tbss` overlapping what follows, the segment's start aligned to the
      larger alignment of the two. Alternative: the initial image in the read-only
      segment (nothing writes it; GNU ld protects it with `PT_GNU_RELRO`).
  40. **Strict typing:** a symbol must be `STT_TLS` in every object that names it or in
      none, and a thread-local relocation must name the `STT_TLS` symbol, not its
      section's symbol. GNU `as` and GCC always write it so. Alternative: accept an
      untyped reference or a section symbol and check only the definition's section.
  41. **An undefined `_GLOBAL_OFFSET_TABLE_` is ignored** (it links no archive member and
      is not in the output); a relocation against it is refused. GNU `as` writes it into
      every object with a thread-local relocation, and GNU ld drops it when nothing uses
      it. Alternative: define the symbol and make an empty table when a relocation uses
      it, as GNU ld does.
  42. **An input with a thread-local section gives a `PT_TLS` segment also when the section
      is empty,** so that a symbol in it has an offset and the thread pointer is set. An
      empty section also counts with its alignment. **GNU ld 2.47 differs** in three
      situations, none of which occurs in the build:
      - only empty sections, `.tdata` aligned to 64: slopld writes a `PT_TLS` with file
        size 0, memory size 0 and alignment 64, GNU ld none;
      - an empty `.tdata` aligned to 8192 before a 4-byte `.tbss` aligned to 256: slopld's
        segment has alignment 8192 and the symbol the offset -0x2000; GNU ld's has
        alignment 256 and the code the offset -0xf00, outside the 0x100 bytes that
        `static-tls.c` allocates for that segment;
      - a 2-byte `.tdata` before an empty `.tbss` aligned to 256: slopld's memory size is
        256, GNU ld's 2; alignment (256) and offsets are the same.
      In each, slopld's offsets fit what `static-tls.c` computes from slopld's segment.
      `slopld-test` pins the three results (`tls-empty-sections-aligned`,
      `tls-empty-tdata-aligned`, `tls-empty-tbss-aligned`).
      Alternatives: no segment when both sections are empty; ignore an empty section's
      alignment.

  Added 2026-12-19 after the maintainer's review:

  43. **The entry point must lie inside the executable segment** (the agent's choice
      following the maintainer's review of 2026-12-19, awaiting the owners): `_start` in a
      `.text` input section (item 13) may still be a label at the end of the last one,
      one byte past the segment; such a link is refused. The segment is the output's
      `.text`, which has no NOBITS part, so `p_filesz` and `p_memsz` are equal and either
      is the bound. A label at the end of its section with more code after it is accepted:
      its address is in the segment. Alternative: accept it as GNU ld 2.47 does, which
      checks no entry address (it also accepts `_start` in data, absolute or common, and
      without `_start` takes the start of `.text` with a warning; items 13 and 27).

  **Issue #224 (2026-12-17, PR #186 review follow-up):** GNU ld's `elf_link_add_archive_symbols`
  starts another pass only when linking a member changes `undefs_tail`, that is, adds a
  name to its undefs list: a new strong undefined reference, a strong undefined
  reference upgrading a weak undefined one, or a common definition of a name not yet in
  the table. A common definition that only replaces an existing weak undefined symbol
  does not add it again, so no pass starts and an earlier member that defines the symbol
  strongly is not linked (observed with GNU ld 2.47). `slopld` records that condition
  for each object added (`ld->undefs_grown` in `ldsym.c`, reset by `ld_add_symbols`)
  and `ld_scan_next()` starts a queued pass only after `ld_scan_rescan()` was called for
  one of them. `slopld-test` pins the case and controls against GNU ld.
- **Why:** the survey bounds the work to what the build needs and makes every refusal a
  deliberate one; each layout and rule choice is the simplest one the ELF audit, the
  kernel's loader and the differential test against GNU ld accept; the arena and the
  checked readers bound memory and keep hostile input from reaching undefined
  behaviour, which the UBSan fuzz run checks.
- **Consequences:** `make check` gains `slopld-test`, `slopld-diff`, `sloparc-test` and
  `slopld-fuzz`. The build still links with GNU ld and archives with GNU ar; 14i
  switches to slopld and sloparc. The assembler (14g, D-142) must produce objects within
  the survey (README §7 lists what slopld accepts) and can share `slopcc/elf.h`.

## D-142 — slopcc's assembler `slopas`: GNU as syntax to ELF64 objects equal to GNU as's (Stage 8 #14g)

*D-140 is 14d's (the code generator, above) and D-141 14h's (the linker and archiver,
above); this entry is D-142, given by the managing agent, and is not renumbered.*

- **Date:** 2026-12-12 · **Status:** agent decision (engineering design inside the
  owners' decisions of D-095: `slopas` is a separate command the `slopcc` driver invokes,
  §1 item 13; sloplibc's four `.S` files are accepted as they are, item 11; original C
  that slopcc can compile itself, items 3-4 and 24; deterministic output for the
  self-hosting fixed point, item 25). The numbered list at the end is the agent's
  choices, awaiting the owners.
- **Problem:** sub-item 14g needs an assembler for everything slopcc emits and for
  sloplibc's `.S` files, whose objects GNU `ld` and `slopld` accept, that is byte-exact
  enough to be checked against GNU `as` and safe on hostile input.
- **Language (the survey, docs/slopcc/README.md §11):** the GNU `as` AT&T x86-64 subset
  that (1) sloplibc's four `.S` files use after `slopcc -E -P`, (2) GCC 16.2.1 emits for
  every C source of every audited binary with the build's real options (511 `gcc -S`
  runs, 2026-12-12: 475,640 instructions, 242 mnemonic spellings, 22 directives;
  surveyed again on 2026-12-19 for the thread features of D-200) and (3) the 14d code
  generator emits (its contract "What slopcc emits" and its run-test programs). The
  instruction table (`slopcc/astab.c`, 427 rows) was written from the Intel SDM Vol. 2
  and the AMD APM Vol. 3 for exactly the mnemonics of that survey, plus the forms of the
  same instructions with other operand sizes and addressing; no table or code of another
  assembler was copied. Anything else is refused with `FILE:LINE: error:` naming the
  construct, never assembled differently: other mnemonics and operand combinations,
  segment registers and overrides other than `%fs:` (choice 27), 32-bit addressing,
  prefixes other than `lock` (choice 28) and `rep` with `movs`/`stos` and `bsf` (the
  `tzcnt` encoding GCC writes for `__builtin_ctz`, added when the merge with `main`
  brought the allocator), `.cfi_*`, `.loc`, `.file N`, relocation operators other than
  the three of choice 29 (`@PLT`, `@GOTPCREL`, …), section groups (`G`, COMDAT), other
  section flags and types, subsections, character constants, comparison and logical
  operators, adding two symbols, a `.set` of a difference that is not known when it is
  read, and a section's name used as a symbol or a label (choice 25).
- **Encoding:** byte-identical to GNU `as` 2.47 for every accepted form, including its
  choices where the manuals allow several encodings: the shortest immediate and
  displacement, `rbp`/`r13` bases with a zero `disp8`, `rsp`/`r12` bases with a SIB,
  register-register forms in GNU's direction, `xchg %eax,%eax` as `87 c0` (90 is `nop`
  in 64-bit mode) and `xchg %rax,%rax` as `90`, `R_X86_64_32` for the displacement of a
  16- or 32-bit `lea`, `PLT32` for a jump that names a symbol without an addend (`PC32`
  if the symbol is a label of a mergeable section), `PLT32` for a call without an
  addend unless its target was, at the call, a label or set to one and not yet global or
  weak, `PC32` in every other case. A `.set` alias of a label is resolved
  as GNU resolves it: a local alias as the label's own position, a global or weak one
  named in the relocation (review round of 2026-12-12). A local alias of an undefined
  symbol gives a relocation to that symbol with the alias's offset added; an alias of a
  common symbol is an error, as in GNU `as` (review of 2026-12-19; before, the
  relocation had no symbol).
- **Relocations to labels:** against the section symbol plus offset, except where GNU
  `as` names the symbol written in the operand: in thread-local sections always, in
  mergeable ones for a PC-relative reference or one with a written addend (the offset of
  a `.set` is none). A numeric label then has GNU's name, `.LN^BK` (the K-th label N),
  and `.` has `L0^A`. A relocation to a symbol that is not written is an internal error
  and gives no object (review of 2026-12-19; before, a numeric label and `.` lost their
  symbol there, and a wrong object was written).
- **Relaxation:** GNU `as`'s algorithm, so that the sizes agree: every jump to a label of
  the same section that is local starts short; passes go through the section in address
  order keeping the growth so far ("stretch"); a backward target uses its address of
  this pass; a forward target uses its address of the last pass plus the stretch,
  except across an alignment while growing (then a target the jump does not reach yet is
  left for the next pass); a displacement outside -128..127 makes the jump near for
  good; alignment padding is recomputed in each pass; passes repeat until nothing
  grows. Jumps never shrink, so the passes end (each grows at least one of finitely many
  jumps). A pass evaluates only the items whose result can differ from their last
  evaluation: every item in the first pass, then an alignment reached with a non-zero
  stretch, a short jump across an item that changed (a backward one in the same pass, a
  forward one in the next) and a forward jump held back by an alignment; addresses come
  from a Fenwick tree of the sizes. The result is the same as evaluating every item in
  every pass (3,000 random relaxation programs gave byte-identical objects with both and
  with GNU `as`); a chain of n jumps that grow one per pass costs about n log n instead
  of n². The work is bounded by `AS_MAX_RELAX_WORK` item evaluations (review round of
  2026-12-12; before, every pass visited every item and a 21,000-jump chain of 2 MB
  reached the bound). The result is a fixed point but
  not always the smallest one (`tests/slopcc/as/obj/relax-order.s` keeps a near jump
  whose displacement would fit in a byte, as GNU `as` does). Proven on the corpus: all
  513 `slopas-diff` objects and 10,000 generated programs have GNU's sizes.
- **Alignment fill:** in code GNU's NOP sequences (the SDM's recommended 1-9 byte NOPs,
  then 10 and 11 bytes with `66`/`2e` prefixes; the remainder first, then 11-byte ones),
  one `0x90` first when data came last in the section (also a data directive that
  writes no byte, `.skip 0` or `.ascii ""`, as GNU), and from 88 bytes of padding a
  `jmp` over the rest (rel8 up to 129 bytes, else rel32); zeros elsewhere; the maximum
  skip as GNU. After the last line a mergeable section is filled in the same way up to
  a multiple of the largest power of 2 that divides its entry size; its alignment does
  not change, and an empty section stays empty.
- **Objects:** ELF64 `ET_REL`, sections in GNU's order (`.text`, `.data`, `.bss`, then
  in order of creation, each `.rela` after its section, `.note.gnu.property` with the
  x86 ISA and feature bits GNU writes, then `.symtab`, `.strtab`, `.shstrtab`; no symbol
  table when there are no symbols), symbols in GNU's order (file, locals, then
  globals; each by creation, the section symbols that relocations use with their section,
  and a `.L` symbol or numeric label that a relocation names at the first directive that
  names it, at the first `.set` or `=` with it on either side, the new symbol before its
  target, or else at the first such relocation; in `.size f, .-g` the symbols of the
  expression come before `f`), type and size of a `.set` alias copied from its
  target as it is at the `.set`, and once more at the end of the input only for an alias
  without an offset of a symbol that was undefined there, local commons at the end of `.bss`, `.ident` in `.comment`. An undefined
  `.weak` symbol that nothing refers to is not written, also with `.type` or a
  visibility, while an undefined `.globl` one is written as a global undefined symbol,
  as GNU `as` does (the maintainer's review of 2026-12-13; before, slopas wrote the weak
  one as well). An undefined `.L` symbol that nothing relocates to is written only if
  `.globl` or `.weak` names it. The header
  definitions are slopld's `slopcc/elf.h` (the one file all three tools include); slopas's
  own additions are in `slopcc/aself.h`.
- **Comparison rule (`tests/slopcc/as_elf.py`):** two objects are the same when their
  ELF headers (except offsets), sections in order (name, type, flags, alignment, entry
  size, size, link and info by name, contents), symbols in order (name, binding, type,
  visibility, section by name, value, size) and relocations in order (offset, type,
  symbol, addend) agree. Not compared: file offsets and the bytes and sizes of the
  string tables (`.strtab`, `.shstrtab`): slopas stores each name once but does not
  merge suffixes as GNU does.
- **Input and limits:** one input file, read whole (at most 64 MiB; lines of any length
  within it, decided by the owners on 2026-12-13, choice 22); every input-controlled size has a limit (README §11 "Limits": 4,000
  sections, 256 MiB per section, 2,000,000 symbols, expressions 64 deep, `.set` chains
  64 long, alignment 2^28, 400,000,000 relaxation item evaluations, 1 GiB of memory);
  reaching one gives a located error, except the memory limit. Memory grows with what the
  input holds (arrays and byte buffers start small and double; a section's bytes are
  copied once for the layout and once into the object), so a section of 256 MiB
  assembles; inputs that reach several limits at once can still reach the memory limit,
  whose error names no line. The size limit for all sections is checked again after
  relaxation, at the alignment or jump that ends beyond it. Assembly stops after 20
  errors. The object is written only when there was no error.
- **Program:** C17 freestanding against sloplibc, the source rules of slopcc
  (README §3), static, audited; one arena for all memory; `slopas`, `slopas-ubsan`
  (UBSan traps) and the fuzz driver `slopas-fuzz` are built and audited by `make`.
- **Options considered:** copying GNU's behaviour only where Slopinux's sources need
  it and differing elsewhere (smaller, but then the differential test could not cover
  generated inputs, and objects would differ from the GNU-built ones in 14i and 14m);
  the smallest-fixed-point relaxation (simpler to state, but different sizes from GNU
  `as` for some inputs); a multi-call binary with `slopcc` (README §3 left it to 14g;
  a separate small binary keeps slopcc's size and its tests apart).
- **Why:** byte equality with GNU `as` makes every object of the build and every
  generated input checkable against the reference without exceptions; refusing instead
  of guessing keeps a mistake from becoming a wrong program.
- **The agent's choices, awaiting the owners:**
  1. `.cfi_*` directives are refused: the build compiles with
     `-fno-asynchronous-unwind-tables` and no `.S` file uses them, so no `.eh_frame` is
     written. Alternatives: generate `.eh_frame` as GNU `as` does; accept and ignore
     them (objects would then differ from GNU's).
  2. Debug information is refused (`.file N "name"`, `.loc`, sections `.debug*`,
     `.zdebug*`; unwind sections `.eh_frame*` too); a plain `.file "name"` gives the
     file symbol. Alternative: DWARF line tables.
  3. Command line: `slopas [--64] -o out.o file.s`; `-o` is required (GNU writes
     `a.out`), exactly one input file, standard input is not read (`-` is refused),
     every other option is an error. GCC's driver also passes `-I DIR` (for
     `.include`, which slopas does not have) and, for `.S` files, `--debug-prefix-map`
     (debug information only); `slopcc`'s driver will not, so slopas refuses them.
     Alternatives: GNU's default output name, reading standard input, accepting and
     ignoring those and more GNU options.
  4. Values that do not fit their field (`.byte 300`, `movb $256, %al`, `.long
     0x100000000`, a `.fill` value that does not fit the at most 4 bytes `.fill` writes
     of it) are errors; GNU `as` warns and truncates (for `.fill` it says nothing).
  5. A symbol defined twice and a `.L` symbol used but never defined are errors.
  6. Local labels: numeric labels `0:` to `99:` only.
  7. `.byte sym` and `.value sym` give `R_X86_64_8` and `R_X86_64_16` as GNU `as` does;
     `slopld` (14h) accepts only `R_X86_64_64`, `PC32`, `PLT32`, `32` and `32S`.
     No Slopinux source and nothing slopcc emits uses them.
  8. Alignments up to 2^28 are accepted (the 14d contract allows `.balign` up to that);
     `slopld` accepts section alignments and `.comm` alignments only up to 65,536.
  9. Sections with any name GNU `as` gives no attributes of its own and the flags `a`,
     `w`, `x`, `M`, `S` and types `@progbits`, `@nobits`, `@note` are accepted, as GNU
     `as` accepts them; `slopld` accepts only `.text*`, `.rodata*`, `.data*`, `.bss*`
     and a few named ones with fixed flags. Alternative: refuse in slopas what slopld
     refuses. Two more objects slopas writes as GNU does and slopld refuses: a symbol
     whose value lies outside its section (`.set A, main2+1000`), and relocations in a
     section slopld does not keep (`.section .comment,"MS",@progbits,1` with `.quad
     main` gives `.rela.comment`).
  10. `.note.gnu.property` is always written, as GNU `as` 2.47 does (slopld drops it).
  11. The string tables are not suffix-merged (see the comparison rule).

  Added in the review round of 2026-12-12 (the review listed choices the code made
  without a record; those changed in that round are recorded with their new behaviour):

  12. (new) `-o` naming the input, by name or through a hard or symbolic link, is refused
      before anything is read or written (GNU `as` refuses it too; slopas used to
      overwrite the input).
  13. (new) What a failed run leaves: nothing is written, truncated or removed when an
      error is found before writing starts, so an existing output file stays as it was
      (stale); slopas removes only a regular file it created in this run when writing it
      fails, and a failed write into an existing file leaves it partly written (said in
      the message); a FIFO, device or directory as output is refused without opening it
      for writing. Alternative: GNU `as`'s behaviour, which removes the output file,
      even one that existed before, when the run fails.
  14. (new) A new object is created with mode 0666 less the umask, as GNU `as` does
      and as slopld creates its archives and link maps; an existing file keeps its mode.
      Before the round slopas used 0644.
  15. (new) `>>` is a logical shift, as in GNU `as`; `/` and `%` are signed (before the
      round `>>` was arithmetic).
  16. (new) Names without `$` (GNU accepts `foo$bar`); mnemonics, registers and
      directives in lower case only (GNU accepts `MOVQ %RAX`).
  17. (new) Diagnostics escape control bytes (below 0x20 and 0x7f) as `\xNN` and are
      cut at 1,024 bytes with `... [cut at 1023 of N bytes]`, as slopld does; bytes from
      0x80 are written as they are. Operands may be as long as a line (before the round
      at most 511 bytes, which slopcc's long symbol names could exceed), and a line as
      long as the input (choice 22).
  18. (new) Section names GNU `as` treats specially (found by experiment with GNU `as`
      2.47, README §11 "Section names"): names whose type or flags GNU changes or
      completes (`.text`, `.data`, `.rodata`, `.bss` and their kin, `.note*`) are
      accepted only with the attributes GNU gives them, or without flags; names GNU
      gives other types or uses for itself (`.init_array`, `.rel*`, `.symtab`,
      `.dynamic`, `.stab*`, `.gnu.lto_*`, …) are refused. Alternatives: GNU's behaviour
      (it completes the flags silently, warns about others, and changes the type).
  19. (new) Shift and rotate counts of 16-, 32- and 64-bit operands, `shld`/`shrd`,
      `bt*` and `psrl*`/`psll*`/`psra*` counts are 0..255 (GNU refuses negative ones
      too); byte shifts and `shufps`/`shufpd`/`pshufd` take -128..255, where GNU also
      takes -129 and 256 with a warning.
  20. (new) Octal escapes with a digit 8 or 9 among their three digits (`"\18"`) are
      refused; GNU `as` reads them as octal digits (`"\18"` is 0x10, `"\189"` 0x89).
  21. (new) Refused where GNU `as` accepts (each a located error, kept in this round):
      a second `.set`/`=` of a symbol, a second `.file`, a second `.size`, a conflicting
      `.type`, `.local` after `.comm`, `.comm` without an alignment, `.p2align N,,0`,
      `\x` with more than two digits and unknown escapes (GNU warns and keeps the
      character), `rep; movsb` written as two statements, `cvtsi2sd (%rax), %xmm0`
      without a suffix (GNU assumes `l`), `sete %eax`, shift counts of 64 or more in
      expressions (GNU warns), juxtaposed strings in `.ascii`, label differences across
      sections (`.quad g - .`, GNU writes `R_X86_64_PC64`). Alternative for each: GNU's
      behaviour.
  22. (new) The limit values of README §11 "Limits" (64 MiB input, 4,000 sections,
      256 MiB of section bytes, 2,000,000 symbols, nesting 64, `.set`
      chains 64, alignment 2^28, 400,000,000 relaxation evaluations, 1 GiB of memory, 20
      errors). The relaxation bound can still be reached by valid input in one shape:
      a long chain of jumps that grow one per pass followed by many alignments that pass
      the growth on (each growth re-evaluates the alignments after it); GNU `as` is
      quadratic on every growing chain.
      **Decided for the line length (the owners, 2026-12-13, relayed by the project
      member who forwards their decisions):** "slopas accepts lines of any length up to
      its existing input size limit. There is no separate line limit." Until then a line
      was at most 65,536 bytes ("line longer than 65536 bytes"), a size chosen to bound
      the line and operand buffers; slopcc's own output went past it (a `.globl` line of
      70,008 bytes in the `longnames` run test of the 14i branch). The two buffers now
      take the longest line of the input, so memory stays proportional to the input
      (a 64 MiB one-line input peaks at about 400 MiB, inside the 1 GiB arena). The other
      values of this choice still await the owners. (With the same message the owners
      settled 32-bit address registers on the compiler's side: slopcc refuses them in
      `__asm__`, and slopas keeps refusing 32-bit addressing.)
  23. (new) Errors found after the last line name the statement they concern (the value,
      the jump, the alignment or jump that makes the sections too large, the item being
      evaluated when the relaxation bound is reached); "string table too large" and "too
      many sections for ELF", which the other limits make unreachable, name the last
      line.
  24. (new, 2026-12-13) `fnstsw` is accepted only with a memory operand or `%ax` (what the
      compiler's `__asm__` uses); refused where GNU `as` accepts: `fnstsw` without an
      operand (GNU assumes `%ax`), the `w` suffix (`fnstsww`, as `fnstcww` already was)
      and the waiting forms `fstsw`/`fstcw`. Alternative: GNU's behaviour.
  25. (new, 2026-12-13; follows the fix the maintainer requested in the review of
      2026-12-13, which offered resolving the name to the section as GNU `as` does, or
      refusing it) A section's name used as a symbol is refused: in every operand
      (data directives, immediates, memory displacements, RIP-relative operands, branch
      targets) and in `.set`, `.size`, `.type`, `.globl`, `.weak`, `.local`, the
      visibility directives and `.comm`; so is a label named like a section. Before,
      slopas made it an ordinary symbol of that name, where GNU `as` relocates against
      the section (a label `.text:`, `.set .data, 1` and `.comm` of a section's name
      GNU refuses too). The check runs after the last line, when every section is
      known, so a name used before its `.section` line is refused as well; the error
      names the line of the name's first use or definition ("section name .text used
      as a symbol (not supported)", "… used as a label …"). A name that never names a
      section of the file (`.quad .foo` with no `.section .foo`) stays an ordinary
      undefined symbol, as before and as in GNU `as`. Sections slopas creates itself
      count only when they exist: `.comment` is a section of the file only with
      `.ident`, so `.quad .comment` without `.ident` is an undefined symbol (as in GNU),
      and with it an error; `.note.gnu.property`, written after the last line, is never
      one (an undefined symbol, as in GNU). No input of `slopas-diff`, no `.S` file of
      the tree and none of the captured 14i/14k assembly uses a section name this way.

  Added on 2026-12-19 for the thread features (`_Thread_local` and the atomics, D-200).
  Each takes what GCC's output for the build's own sources and sloplibc's `.S` files use
  and refuses the rest; where a form is accepted, its bytes are GNU `as`'s:

  26. (new) New instructions: `cmpxchg` and `xadd`, in the sizes `b w l q`. Refused:
      `cmpxchg8b`, `cmpxchg16b`, `mfence` and the other fences, which no source
      produces. Alternative: add their rows now.
  27. (new) `%fs:` is the only segment override, and segment registers are no operands.
      It is refused with a `%rip`-relative operand, with a symbol that has no `@tpoff`
      (both would reach an address that is no thread-local variable), and with `lea`,
      which ignores it (GNU `as` warns). Alternatives: `%gs:` and the other four
      overrides; GNU's behaviour for the three refused uses.
  28. (new) `lock` is accepted in the same statement before `adc`, `add`, `and`, `btc`,
      `btr`, `bts`, `cmpxchg`, `dec`, `inc`, `neg`, `not`, `or`, `sbb`, `sub`, `xadd`,
      `xchg` and `xor` with a memory destination (for `xchg` either operand), the
      Intel SDM's list without `cmpxchg8b`/`cmpxchg16b`. `lock` alone in a statement
      (`lock; xaddl …`) is refused. Alternative: GNU's behaviour, which accepts `lock`
      as a statement of its own, before any instruction.
  29. (new) Relocation operators, in lower case and directly after a symbol: `@tpoff` in
      a sign-extended 32-bit field of an instruction (`R_X86_64_TPOFF32`); `@gottpoff`
      in `movq` and `addq` from `x@gottpoff(%rip)` to a register (`R_X86_64_GOTTPOFF`,
      the two forms of the psABI's initial-exec model); `@dtpoff` in `.quad` only
      (`R_X86_64_DTPOFF64`), because the file-scope `__asm__` of
      `tests/rust/optional-init.c` has it. Refused: `@dtpoff` everywhere else (also in
      `.long`, which no source needs), `@tlsgd`, `@tlsld`, `@tpoff` in `.long`, `.quad`
      and `movabsq`, `@PLT` and the rest, `x+4@tpoff`, upper case, and an operator on a
      numeric label. Alternatives: the general-dynamic and local-dynamic models, which
      a static executable never needs; GNU's other spellings.
  30. (new) Symbol and operator must agree: a label of a TLS section used without an
      operator is refused (GNU `as` writes an ordinary relocation to it), except as the
      target of a `jmp` or conditional jump in the same section, if the label is not weak
      (no relocation is needed; the bytes are GNU's). Refused is also an operator on a
      constant, a common symbol, a function or a label outside the TLS
      sections. `x@gottpoff(%rip)` inside the section that defines a local `x` is
      refused too: GNU `as` writes the distance to `x` instead of the one to its GOT
      slot, without a message. An undefined symbol may be used both with and without an
      operator: nothing in the file says which is wrong, and the object is GNU's.
      Alternative: GNU's behaviour.
  31. (new) An input with one of the operators gives an object with the undefined global
      symbol `_GLOBAL_OFFSET_TABLE_`, as GNU `as` writes it, although no relocation
      refers to it; slopld ignores it when it is unused. Alternative: leave it out, which ends the
      byte equality of the symbol table for every such object.
  32. (new) `.tdata` and `.tbss` (or followed by `.…`) only with `"awT"` (`.tbss` with
      `@nobits`); without flags, or with `"aw"`, they are refused, where GNU `as`
      completes the flags silently. The flag `T` on any other name, `.tls_common` and
      `.type x, @tls_object` are refused. Alternatives: GNU's behaviour; `T` on
      any section name.
  33. (new) `.pushsection` takes the arguments of `.section` without a subsection, at
      most 64 deep; `.popsection` without a `.pushsection` is an error (GNU `as` warns).
      `.previous` and `.subsection` stay refused. A file may end with sections pushed,
      as with GNU `as`. Alternative: GNU's behaviour.
  34. (new) A number may have one suffix `L`, because the system call numbers in
      `slop_syscall.h` have it and `thread-start.S` uses them (`$11L`). Refused: `l`,
      `U`, `UL`, `LL`, `ULL`, which GNU `as` ignores as well, and any suffix on the scale
      factor of a memory operand (`(%rax,%rax,8L)`), which is no expression and where GNU
      `as` accepts the `L`. Alternative: all of them.
  35. (new, review of 2026-12-19; corrected in its second round) `_GLOBAL_OFFSET_TABLE_`
      cannot be defined by the file: refused as a label, as the symbol of `.set`, `=` and
      `.comm`, and in `.local`. A reference to it, also through a local `.set` alias, is
      refused in a field of 4 or 8 bytes, where GNU `as` writes `R_X86_64_GOTPC32` or
      `R_X86_64_GOTPC64`. Accepted, with GNU's ordinary relocations: the target of a
      `call` or jump without an addend, a field of 1 or 2 bytes, and a TLS operator on
      it. No input of `slopas-diff` names it. Alternative: write what GNU `as` writes
      (the `GOTPC` relocations, which slopld then has to link, and the changed values and
      types it gives a symbol of that name which the file defines).

  Added in the second round of the review of 2026-12-19. No input of `slopas-diff` has
  any of these forms. The alternative to each is to write what GNU `as` writes:

  36. (new) A symbol set to another one that is only later set to a constant (`x = k`,
      then `.set k, 1`) cannot be used in an expression after that: GNU `as` gives the
      value in some places and in others a relocation to symbol 0.
  37. (new) A global or weak constant, or a local symbol set to one, is refused in a
      field that comes before the line giving its value (`.quad k` before `.set k, 1`
      with `.globl k`): GNU `as` writes a relocation to the symbol. A local one is
      accepted, and so is every constant after its value is known.
  38. (new) Common symbols, also those of `.local` with `.comm`, in either order: no
      `.size` (GNU `as` ignores it, except after a `.local` `.comm`, where it replaces
      the size in the symbol table), no `.type` other than `@object` (GNU `as` refuses it after
      `.comm`, ignores it before, and with `.local` writes it), no `.weak` (GNU `as`
      refuses it too).
  39. (new) A second visibility directive for a symbol with another visibility: GNU `as`
      keeps the first one and warns.
  40. (new) `#NO_APP` as the first line: GNU `as` then reads the file without removing
      comments and spaces, for compilers that promise to write none. Elsewhere it is a
      comment, as in GNU `as`.

  Added after the maintainer's review of 2026-12-19:

  41. (new; the agent's choice following that review, awaiting the owners) An assignment
      to `.` (`. = .+8`, `.set ., 8`, `.equ ., 8`) is refused: "assignment to . (the
      location counter) is not supported". GNU `as` moves the location counter and fills
      the space; slopas used to create a symbol named `.` and write no bytes, without a
      message. Reading `.` in expressions is unchanged. A label `.:` and directives such as
      `.globl .` name an ordinary symbol, as in GNU `as`. No input of `slopas-diff` assigns
      to `.`. Alternative: implement the assignment as GNU `as` does (also `.org`, which is
      refused as an unknown directive).
- **Consequences:** `make check` gains `slopas-test`, `slopas-diff` and `slopas-fuzz`;
  14i can assemble sloplibc with `slopas`; the code generator must keep to the
  accepted subset (README §11 handoff).

## D-143 — slopcc's floating point: constant expressions and code generation (Stage 8 #14e)

*The number was given by the managing agent.*

- **Date:** 2026-12-12 · **Status:** agent decision (engineering design inside the
  owner's decisions of D-095, D-113 and D-140: no floating point in slopcc's own code,
  the System V ABI, the contract with the assembler of README §10); the numbered choices
  below await the owners.
- **Problem:** sub-item 14e must compile C17's real floating types — `float`, `double`
  and `long double` (the x87 80-bit format) — in every place the integer types already
  work: arithmetic, comparisons with unordered NaNs, every conversion to and from every
  integer type and `_Bool`, unary operators and compound assignment, parameters, results
  and calls in both directions with GCC-compiled code, structure members and static
  initializers, and the floating builtins sloplibc uses. Floating constant expressions
  must get the values GCC gives them, without floating point in slopcc (D-095), and the
  required ones must be checked where 14c could not (D-113).
- **Options considered:** for constant values, the host's floating point (forbidden by
  D-095, and the host may lack an 80-bit type) or a software floating-point emulation
  with its own rounding at each step (every step must then be proved right) against
  exact rational arithmetic on big integers rounded once (chosen: correct by
  construction, and GCC is the oracle for the result). For `float` and `double` code,
  the x87 for everything (one code path, but excess precision unlike GCC and the ABI's
  SSE registers) against SSE2 scalar instructions (chosen; the System V ABI's
  `FLT_EVAL_METHOD` 0), with the x87 for `long double` only.
- **Choice:**
  - Constants: `slopcc/sbig.c` (unsigned big integers) and `slopcc/sfval.c` (finite
    values as an exact `sig * 2^exp`, infinities, NaNs): decimal and hexadecimal
    constants, `+ - * /`, comparisons, negation and every conversion are computed exactly
    and rounded once, to nearest with ties to even (C17 F.8.4). A floating constant
    expression carries its value; a conversion of one to an integer type is range-checked
    exactly wherever it is evaluated in a required constant expression (6.3.1.4p1, 6.6p4),
    which removes three limits 14c left to 14e (D-113): `static int i = 1e300 + 0;` is now
    an error, `static int u = 0.0 && 1 / 0;` is valid, and `(_Bool)` of a tiny constant
    has its exact value.
  - IR: types `f32`, `f64` and `f80`; `itof` (from a signed 64-bit integer), `ftoi` (to
    a signed 64-bit integer, truncating), `fconv`, `fdiv`; every other conversion is
    built from these in `lexpr.c` (README §13). In a function with an `f80` vreg every
    vreg, integer ones too, and the scratch home get 16-byte homes; other functions keep
    8-byte homes.
  - Back end: `float` and `double` in SSE2 registers through memory homes; `long double`
    on the x87 stack, loaded and stored with `fldt`/`fstpt`, never kept there between
    two IR instructions. Calling convention: the System V classification for scalars
    (`%xmm0-7` for `float` and `double`, the stack for `long double`, 16 bytes aligned;
    results in `%xmm0` and `%st(0)`).
  - The contract with the assembler (README §10 "What slopcc emits") gains exactly the
    instructions listed in README §13; static data stays `.byte`/`.zero`/`.quad`.
  - `__STDC_NO_COMPLEX__` is defined; `_Complex` stays refused (no source uses it).
  - Tests: README §13 "Tests"; `make check` gains `slopcc-float-consts`, and
    `slopcc-codegen-fuzz` generates floating code.
- **The agent's choices, awaiting the owners** (each built in its most conservative
  reading that agrees with GCC, with its alternatives):
  1. **Floating constants outside their type's range are accepted** (`1e400` is a
     `double` infinity, `1e39f` a `float` one, `0x1p16384L` a `long double` one), with
     GCC's value, and so is a constant expression that overflows (`1e308 * 10`). C17
     6.4.4p2 requires a constant's value to be representable; GCC only warns. This is the
     owners' open point. Alternatives: (a) as now; (b) an error for a constant out of its
     type's range (6.4.4p2), keeping overflow of an operation an infinity (Annex F);
     (c) an error for both.
  2. **NaNs in constant expressions follow GCC's folding**, so that static data is
     byte-identical to GCC's: the default quiet payload, an operation with a NaN operand
     gives its first NaN operand, an invalid operation (`inf - inf`, `0 * inf`, `0 / 0`)
     gives a NaN whose sign follows the exact result's sign rule. The processor gives
     the negative "default NaN" at run time, so `0.0 / 0.0` folded and the same division
     at run time differ in the sign of the NaN (as with GCC). Alternatives: (a) as now;
     (b) fold invalid operations to the processor's default NaN; (c) not fold invalid
     operations.
  3. **A NaN with a payload is refused** (`__builtin_nan` with a nonempty string: "not
     supported yet", no source uses one). Alternatives: (a) as now; (b) parse the payload
     as `strtoull` does, as GCC does.
  4. **Every comparison is quiet** (`ucomiss`, `ucomisd`, `fucomip`): `<`, `<=`, `>`,
     `>=` with a NaN operand give 0 without raising the invalid exception that IEEE 754
     and C17 F.9.3 ask of them. No flag is observable without `<fenv.h>`, which sloplibc
     does not have. Alternatives: (a) as now; (b) signalling compares (`comiss`, `comisd`,
     `fcomip`) for the relational operators, as GCC does, three more mnemonics.
  5. **`__builtin_signbit` gives 0 or 1** (C17 7.12.3.6 asks only for a nonzero value
     for a negative sign; GCC 16.2.1 `-O2` gives 1 for a `double`, the sign bit in place
     for a `float`, -2147483648, and 512 for a `long double`). Alternatives: (a) as now;
     (b) GCC's values, which depend only on the type (the same at `-O0` and `-O2`; 1
     when GCC folds a constant operand).
  6. **`long double` to an integer switches the x87 rounding mode** (`fnstcw`, `fldcw`
     with rounding toward zero, `fistpq`, `fldcw` back), as GCC does for the x86-64
     baseline. Alternatives: (a) as now; (b) `fisttpq`, one instruction but SSE3, which
     the x86-64 baseline does not guarantee.
  7. **Only the 64-bit forms of the integer conversions** (`cvtsi2sdq`, `cvttsd2siq`,
     ...): a 32-bit operand is extended to 64 bits first, an `unsigned long` is handled by
     halving or by comparison with 2^63. Fewer instruction forms for the assembler, at
     the cost of an extension. Alternatives: (a) as now; (b) the 32-bit forms as well, as
     GCC uses.
  8. **`%al` holds the number of SSE registers used** for a call through a function
     type without a prototype (extending D-140 choice 4, where it was always 0);
     `slopcc-codegen-test` checks the count in the assembly.
     Alternatives: (a) as now; (b) always 8, the upper bound; (c) set it for no call.
  9. **Floating constants in code are immediates**: a known value is written into its
     home with integer moves of its bit pattern (`movl`, `movq`, `movabsq`; `movw` for
     the sign and exponent of a `long double`), not loaded from a `.rodata` constant as
     GCC does. No new directive or data label. Alternatives: (a) as now; (b) a `.rodata`
     constant pool.
  10. **`long double` loads and stores between memory and a home go through the x87**
      (`fldt M` then `fstpt` to the home, `fldt` from the home then `fstpt M`), not
      through two integer moves of 8 and 2 bytes: one load and one store form for the
      assembler, the same bytes for every value (an 80-bit load converts nothing). A
      copy from one vreg's 16-byte home to another's (`IR_COPY`) is two `movq` through
      `%rax`, as for any 16 bytes. Alternatives: (a) as now; (b) integer moves for the
      loads and stores too.
  11. **An evaluated floating conversion out of range is an error in every required
      constant expression** ("floating value out of the range of the integer type in a
      constant expression"), now also for a floating expression that is not a constant
      (`(char)1e3` evaluated, `1 ? 1e300 : 0` converted to `int`). GCC rejects most of
      these and only warns in some places; the GCC check of `slopcc-sema-fuzz` counts the
      rest in the strict class of D-113. Alternatives: (a) as now; (b) accept with GCC
      where it only warns.
  12. **A GCC `-O2` disagreement in the code generation fuzzer passes only for a listed
      program.** When slopcc's and GCC `-O2`'s outputs differ, the unit is built again
      by GCC at `-O0` with the undefined-behaviour sanitizer trapping (that build only).
      If it traps or differs from slopcc, the unit fails. If it gives exactly slopcc's
      output, every differing program must be in the fuzzer's table `KNOWN_GCC_O2`
      (seed, program, what is known), or the unit fails; `codegen_fuzz_selftest.py`
      checks this. **The table is empty since 2026-12-19:** with `-frounding-math` (choice
      13) all 10,000 programs of seed 14 agree under Rosetta too, so its two entries were
      taken out. The check build and the table stay, so that the next disagreement shown
      not to be slopcc's can be listed by name instead of weakening the comparison for
      every program. Until then the table listed seed 14 programs 629 and 4570, the two
      disagreements that 10,000 programs of seed 14 (CI's run) gave locally under Rosetta;
      both programs differ under Rosetta only and agree on native x86_64 with the same GCC
      16.2.1 (issue #225), so this is an x86 emulator effect, not a confirmed GCC fault,
      and the entries were a Rosetta allowance. What is known (GCC 16.2.1; run-time
      results from the dev container, x86-64 under Rosetta, and the native x86_64 run):
      - program 629: under Rosetta, removed by `-O1` or `-O2 -fno-inline`, not by
        `-fno-tree-vrp`, `-fno-thread-jumps` or both; the independent review derived the
        correct value (a NaN, which slopcc and `-O0` give) by hand and called it a GCC
        fault with high confidence, but from Rosetta runs only; it does not differ on
        native x86_64;
      - program 4570: under Rosetta, differs only inside its unit of 100 programs;
        removed by `-fno-thread-jumps` or `-fno-inline`, not by `-fno-tree-vrp`; does
        not differ on native x86_64;
      - seed 7 program 303 (no longer generated in its old form, so not listed): a GCC
        bug, confirmed from GCC's assembly by the review and by a 12-line reproducer
        (README §13) whose `-O2` code returns minus infinity, on the edge that runs, for
        any value that is not a NaN; removed by `-fno-tree-vrp`, `-fno-thread-jumps` or
        `-fno-inline`.
      That CI's seed 14 run would fail without the check build is an expectation from
      these local runs under Rosetta; CI has not reached `slopcc-codegen-fuzz` on this
      branch yet, and a native x86_64 run with the same GCC agrees. Alternatives: (a) as
      now; (b) GCC `-O2` with optimisation flags turned off for the oracle:
      `-fno-tree-vrp -fno-thread-jumps` does not remove program 629, only `-fno-inline`
      (or `-O1`) removes all three; (c) GCC `-O0` or `-O1` as the oracle (loses `-O2`'s
      sensitivity to undefined behaviour in the generator, which found a generator bug
      in 14d); (d) leave the run failing until Rosetta is fixed.
  13. **The code generation fuzzer runs GCC with `-frounding-math`** (2026-12-19). GCC
      16.2.1 otherwise folds `0.0 - x`, `0.0 + -x`, `-x - -0.0` and `0.0 + x * -1.0` into
      `-x` when `x` comes from an integer, at every level, and gives `-0.0` for 0 where C17
      F.9.2 requires `+0.0`. With the option it is right in all of 57,371 expressions tried
      (1,669 wrong without it; README §13), and slopcc gets every constant as the program
      writes it. The cost: GCC computes inexact constant operations at run time instead of
      folding them, so the fuzzer compares slopcc's folding with the processor and no
      longer with GCC's own (`slopcc-float-consts` still does that, bit for bit), and GCC's
      documentation calls the option experimental. Alternatives: (a) as now; (b) the
      earlier filter: constants left of `-`, and those added to or subtracted from an
      operand with a minus sign, read from a volatile object, which kept 1,125
      constants in 500 programs of seed 14 out of slopcc's sight;
      (c) a filter for the faulty forms only: one that looked for a negation, or a product
      or quotient with a negative constant, under casts and parentheses still missed 126 of
      the wrong expressions, so it would have to imitate GCC's simplifier.
- **Why:** exact arithmetic is the only way to match GCC's constants bit for bit without
  floating point in slopcc; SSE2 for `float` and `double` is what the ABI and GCC use, so
  calls cross between the compilers unchanged; one spelling per instruction keeps the
  assembler small.
- **Consequences:** no real source is refused for floating point any more (README §10
  "Real sources"); the code is as slow as the integer code of D-140 (every value through
  memory), which 14l is to improve. One GCC deviation from C17 was found and is not
  imitated: GCC 16.2.1 turns `0.0 - x`, `0.0 + -x`, `-x - -0.0` and `0.0 + x * -1.0` into `-x`
  even at `-O0` when `x` comes from an integer (also when the zero is a constant
  expression), which gives `-0.0` for `x == 0` where C17 F.9.2 requires `+0.0`; the fuzzer
  avoids it with `-frounding-math` (choice 13) and observes the sign of every zero, and
  `run/float` states the right signs (README §13 "Tests").

## D-144 — slopcc's variadic functions, structures by value, the rest of the ABI, `__int128`, builtins and `__asm__` (Stage 8 #14f)

*The number was given by the managing agent.*

- **Date:** 2026-12-13 · **Status:** agent decision (engineering design inside the
  owners' decisions of D-095, D-140 and D-143: the System V x86-64 ABI, no libgcc, no
  `memcpy`/`memset` calls introduced by the compiler, `_Thread_local` unsupported
  (replaced on 2026-12-19 by D-200: items 23-28 below), function sizes unchanged, the contract with the assembler of README §10); the
  numbered choices below are the agent's and await the owners.
- **Problem:** sub-item 14f must compile variadic definitions and calls, structures and
  unions passed and returned by value (interoperating with GCC both ways), the rest of
  the calling convention, `__int128` with every operation and conversion and no libgcc,
  every `__builtin_*` the sources use and their `__asm__` statements (README §14).
- **Options considered:** for `__int128`, a back-end type with its own instruction
  forms for every operation (many new forms for the assembler) against lowering every
  operation to 64-bit IR on the halves right where it is built (chosen: the back end
  only moves 16 bytes and gains one instruction, `mulq`); for division and the floating
  conversions, helper functions in sloplibc (a runtime dependency of every program
  using `__int128`, and libgcc's names would be tempting) against inline code (chosen,
  choice 1). For structures by value, a register-class aggregate kept in vregs (new
  IR forms for partial values) against copying it through a frame slot that the
  registers are loaded from and stored to (chosen: the existing memory forms only).
  For `__asm__`, a general constraint solver against exactly the subset the sources
  use plus its obvious neighbours (chosen; the rest is refused, choice 8).
- **Choice:** as README §14 describes, with these choices of the agent:
  1. **`__int128` division and remainder are inline** (a 64-bit `div` when it is
     enough, otherwise restoring long division in 128 steps; signed on the magnitudes),
     with no helper function. Alternatives: (a) as now; (b) a slopcc helper in
     sloplibc (smaller code, one runtime dependency); (c) libgcc-compatible names in
     sloplibc (`__udivti3`, ...; would also let GCC-compiled code use them).
  2. **Conversions between `__int128` and the floating types are inline** (integer
     rounding to nearest even, then an exact conversion and a power-of-two scale;
     the other way by truncating the value scaled by 2^-64). Alternatives: (a) as now;
     (b) helpers as in 1 (b) or (c).
  3. **The overflow builtins with a 128-bit operand or result are refused** (not
     supported yet; no source has one). Alternatives: (a) as now; (b) implement them
     with 256-bit intermediate values.
  4. **`__builtin_memcpy` is inline**, never a call of `memcpy`, in line with D-140's
     rule for structure copies (GCC calls `memcpy` for a variable size): `rep movsb`,
     or for a constant size up to 16 the loads and stores of choice 15.
     Alternatives: (a) as now; (b) call `memcpy` (smaller code; a call introduced by
     the compiler, against the owners' rule).
  5. **`__builtin_unreachable` emits nothing** (control does not reach it; with
     nothing after it the function's code simply ends). Alternatives: (a) as now;
     (b) `ud2` (needs a new instruction form; 14k's trap instrumentation decides that).
  6. **`__builtin_clz` and `__builtin_ctz` of 0 are left undefined** (C and GCC leave
     them undefined; slopcc gives whatever `bsr`/`bsf` leave). Alternatives: (a) as
     now; (b) define them as the width (needs a test and a branch).
  7. **Structures by value go through frame slots.** A register-class argument is
     copied into a slot of its size rounded up to eightbytes and loaded from it; a
     MEMORY argument is copied by the call sequence from the object to the stack with
     `rep movsb` after every argument has been evaluated, **and since 2026-12-19 first
     into a slot of its own where a later argument may change the object (the owners'
     decision at the end of this choice)** (C17 6.5.2.2p10 leaves the
     order open: an argument that changes the object is unsequenced or indeterminately
     sequenced with its lvalue conversion); a result always lands in a fresh
     temporary, never directly in the destination. Alternatives: (a) as it was; (b) copy
     MEMORY arguments into temporaries while evaluating them (one more copy); (c) pass
     the destination as the hidden pointer when it cannot alias (fewer copies, needs
     alias analysis, 14l).
     *Added in the review round:* the reasoning above covers an argument that is an
     lvalue (or a comma or `?:` result naming one), where either value is allowed. It
     does not cover an assignment expression: in `f(x = mk(1), g())`, where `g` writes
     `x.a[0] = 999`, the argument's value is the value stored (C17 6.5.16p3), so it is 1
     whichever way the calls are ordered, but slopcc passes `x`'s address and copies at
     the call, after `g`, and passes 999. Measured (2026-12-13, GCC 16.2.1 `-O0` and
     `-O2`, the same values): `f(x = mk(1), g())` slopcc 999, GCC 1 (GCC evaluates the
     arguments from right to left, so `g` runs first); `h(g(), x = mk(2))` slopcc 2,
     GCC 999 (GCC defers the copy the same way); `f(x, g())`, `f((0, x), g())` and
     `f(c ? x : y, g())` both 999 (either value allowed). The standard fixes no
     evaluation order in any of these, and GCC has the same deferral in the mirrored
     order, so the code is unchanged; alternative (b) is the fix if the owners want the
     assignment case to give the stored value.
     **Decided by the owners (2026-12-19, relayed by the managing agent):** "Fix it in
     the code-generation step: such an argument is copied when it is worked out (one more
     copy)." So alternative (b), and the paragraph above is history: both
     `f(x = mk(1), g())` and `h(g(), x = mk(2))` now pass the value stored. Built as: a
     MEMORY (or X87) argument is copied into a frame slot right after it is evaluated,
     unless the copy could not be seen: no later argument contains anything but names,
     constants and operators that change nothing (a call, an assignment, `++`, a builtin,
     `?:`, a comma or anything else counts as a change; there is no other analysis), or
     the argument is a temporary already (a call's result, `va_arg`). Register-class
     arguments were always copied when evaluated and were right. The same copy makes
     `f(x, g())`, `f((0, x), g())` and `f(c ? x : y, g())` pass the value before `g`,
     which is the left-to-right order of D-140 choice 13; C allows either value there, and
     GCC 16.2.1 still gives 999 in them and in `h(g(), x = mk(2))`.
  8. **The `__asm__` subset** of README §14: the constraints `a c d S D r x t m`, a
     matching digit, `= + &`; the clobbers `memory`, `cc`, caller-saved registers;
     `%N`, `%[name]`, `%%`; operands written by size; no `#APP` comments; an empty
     template line writes nothing. Refused: other constraints and alternatives, operand
     modifiers, callee-saved clobbers (slopcc saves only `%rbp`), x87 stack clobbers
     (choice 16), bit-field and `__int128` operands, more operands than free registers.
     Alternatives: (a) as now; (b) a larger subset when a source needs it.
     **Decided by the owners (2026-12-13, relayed by the project member who forwards
     their decisions):** "In `__asm__`, slopcc refuses a 32-bit register used as an
     address register, with a clear error; the run test that does it is changed to a
     64-bit operand. The assembler is not taught 32-bit addressing." Built as: a
     general-register operand substituted inside parentheses of the template (a base
     or index register of a memory reference: `1(%1)`, `(%1,%2,4)`, `(,%1,1)`,
     `%[name]` there) whose register is narrower than 64 bits (32, 16 or 8) is an error
     at the operand, "__asm__ operand N, a register of W bits, is a base or index
     register of a memory reference in the template (decided: only 64-bit address
     registers, D-144); use a 64-bit operand (long, unsigned long or a pointer)". The
     template's parentheses are counted on each line (a newline or `;` ends one);
     nothing else of its text is parsed. A narrow register operand outside
     parentheses (`movl %1, %0`) and an `m` operand (an address slopcc forms itself,
     always with 64-bit registers) are unchanged. Text the template writes literally,
     such as `(%%ecx)`, is passed through as before and is the assembler's to refuse.
     `run/asm`'s `leal 1(%1), %0` now has a `long` operand (`leal 1(%rcx), %eax`). No
     source uses a narrow address register; after the change no memory reference in
     the emitted assembly of the run tests, the ABI matrix or the real sources has a
     narrow base or index register (README §14).
  9. **A variadic function always saves `%xmm0`-`%xmm7`** in its register save area
     (8 bytes each, `movsd`), without GCC's `testb %al, %al` guard. Alternatives: (a) as
     now (one code path, no new instruction; costs eight stores per call); (b) the
     guard (a `testb` and a branch: new forms).
  10. **`%al` is the exact number of vector registers a variadic call uses** (as for
      calls without a prototype, D-143 choice 8). Alternatives: (a) as now; (b) always
      8 (an upper bound the ABI allows).
  11. **An eightbyte with no member is NO_CLASS and takes no register** (a 16-byte
      structure aligned to 16 whose second eightbyte is padding goes in one register),
      as GCC does (`SA16`, `SA16d` in the ABI matrix). Alternatives: (a) as now; (b)
      pass it in two registers (disagrees with GCC).
  12. **A member at an unaligned offset (a `packed` structure) makes the aggregate
      MEMORY**, as the ABI's step 1 reads and as GCC does (`Spk5`, `Spk9`, `Spkd` in
      the matrix; `Spk8`, packed but aligned, stays INTEGER). Alternatives: (a) as now;
      (b) classify by bytes.
      *Corrected 2026-12-20 (the maintainer's review of the 14f pull request):* from the
      first version (2026-12-13) the offset tested was the member's in the structure that
      declares it, not in the whole argument, and the alignment was that of the member's
      type, also when that is a structure. So
      `struct { char c; struct packed { int x; } i; }` (`x` at 1) was passed in a register
      where GCC 16.2.1 uses the stack, and
      `struct { char c[3]; struct packed { char b; int x; } i; }` (`x` at 4) the other way
      round; results were wrong in the same way. Now every scalar, at any depth, is tested
      at its offset in the argument. The ABI matrix had packed structures only on their
      own, never inside another type, so it could not see it; now it has both layouts,
      their neighbours and random nests. Comparing GCC's class of random nested layouts
      with slopcc's showed where GCC departs from the ABI's text or fills a gap in it.
      slopcc follows GCC there, the agent's choice, because code from the two must be able
      to call each other:
      - *arrays:* only the first element is classified, and its classes are repeated over
        the array's other eightbytes. `struct packed { int x; char b; } a[3]` is INTEGER,
        INTEGER though its second `x` is at 5 (the ABI's text: MEMORY);
      - *bit-fields of a union* count as an integer of 1, 2 or 4 bytes, the smallest that
        holds the width, and must be aligned like one; a zero width is class INTEGER
        (`union { double d; unsigned : 0; }` goes in a general register);
      - *bit-fields of a structure* have no alignment, except one of exactly 16 or 32 bits
        that is not packed and lies where a `short` or `int` could: it counts as one;
      - *the post-merger cleanup* (X87UP without X87 gives MEMORY) is applied to every
        nested structure and union, not only to the outermost.

      Alternatives: (a) as now; (b) the ABI's text for these four (disagrees with GCC on
      such types); (c) refuse such types by value.
  13. **Structures aligned to more than 16 bytes by value are refused** (no source
      has one; their stack slots would need more than the 16-byte frame alignment of
      D-140). Alternatives: (a) as now; (b) support them with a realigned frame.
  14. **The test oracle avoids libgcc.** GCC compiles `__int128` division and the
      floating conversions into libgcc calls, which no Slopinux program may link: the
      GCC build of `run/int128` uses reference implementations written in the test
      (`#ifndef RUNTEST_SLOPCC`), whose output was checked in Python, and the fuzzer
      does not generate these operations. Alternatives: (a) as now; (b) a test-only
      link of GCC builds with libgcc (outside the ELF audit; a host binary never put in
      an image).

  *Added in the review round (2026-12-13): choices the code made that this record did
  not list, and two new ones.*

  15. **Copies of a constant size up to 16 bytes are loads and stores** of 8, 4, 2 and
      1 bytes through `%rax` at increasing offsets (structure copies, and a
      `__builtin_memcpy` whose size is a constant expression); larger ones, sizes known
      only at run time and copies from or to a volatile structure stay `rep movsb`
      (D-140 choice 17 unchanged). Cause: libc-test's debug-allocator build compiled by
      slopcc took 141 s under `qemu-x86_64` against 35 s for `gcc -O0`, the 8-byte
      `__builtin_memcpy` in `debug_poison_check` being a `rep movsb` of 8 bytes (the
      14i review). 16 is the largest register-class aggregate, so every structure
      passed or returned in registers and every 8-byte word copy is covered, while a
      copy grows by at most 8 instructions (15 bytes: 8 + 4 + 2 + 1); only forms of §10
      are used. The real sources grow by 2,098 lines of assembly (0.10%). Alternatives:
      (a) as now; (b) 8 bytes only (just the word copies); (c) 32 or 64 bytes (more
      code for fewer `rep` starts); (d) leave everything to 14l's optimizer.
  16. **`__asm__` clobbers of the x87 stack (`"st"`, `"st(1)"`-`"st(7)"`) are refused**
      as not supported yet. With `"st"` GCC treats a `t` input as popped by the
      template; slopcc pops such an input itself after the template, so it would pop
      twice (a stack underflow, the invalid and stack-fault flags set). No source has
      such a clobber. Alternatives: (a) as now; (b) honour `"st"`: no pop after the
      template when an input-only `t` operand is clobbered, and the `st(N)` names
      accepted as no-ops (before the review round they were accepted and ignored).
  17. **The builtins of 14f are never folded:** `__builtin_clz`, `ctz`, `bswap` and the
      overflow builtins of constants are calls, not constant expressions, so a context
      that needs one (`static int z = __builtin_clz(16);`, an array size,
      `_Static_assert`) refuses them as not a constant expression; GCC folds them. C17
      does not require folding (a call is not an integer constant expression), and the
      owners decided this for `clz`/`ctz` already (README §1 item 14). Alternatives:
      (a) as now; (b) fold them like GCC.
  18. **A basic `__asm__` (no colon) follows the extended-template rules:** `%` must be
      written `%%`, so `__asm__("movq %rsp, %rax")` is refused (a template operand
      form not supported) where GCC copies basic asm text literally. The four
      statements of the sources are extended ones; no basic statement in the sources
      reaches this. Alternatives: (a) as now; (b) copy basic asm text literally.
  19. **Several letters in one constraint** (`"rm"`, `"rx"`, `"+rm"`) are accepted and
      resolved by the fixed order `a c d S D`, `r`, `x`, `t`, `m`: the first letter
      that applies wins (`"rm"` is always a register). Alternatives with commas (GCC's
      multiple alternatives) stay refused. Alternatives: (a) as now; (b) refuse several
      letters too; (c) prefer `m` when no register is free.
  20. **`r` operands get `%rax %rcx %rdx %rsi %rdi %r8 %r9` only** (never `%r10` or
      `%r11`, which the code generator uses as scratch), each register held by at most
      one operand: an output never shares a register with an input (GCC may), so eight
      `r` operands are refused (GCC accepts them). Alternatives: (a) as now; (b) let
      an output share a dead input's register (as GCC, without `&`); (c) add `%r10`
      and `%r11`.
  21. **An `__int128` shift count is reduced modulo 128** (a count of 128 or more, or
      a negative one, is undefined behaviour, C17 6.5.7p3; this gives a defined result
      from three code paths instead of four). Alternatives: (a) as now; (b) no
      reduction (a count of 128 or more takes the path for 64 and above and gives 0 or
      the sign).
  22. **A zero `__int128` divisor divides by zero in `div`** (SIGFPE), whatever the
      dividend: the division sends a divisor with a zero high half and a zero low half
      to the 64-bit path, where `div` faults, as for the other integer types (undefined
      behaviour, C17 6.5.5p5; `run/int128` checks it in a child process). Alternatives:
      (a) as now; (b) let a zero divisor run the long division (a quotient of all
      ones, no fault).

  *Added 2026-12-19 for the thread features (D-200), the agent's choices, awaiting the
  owners (the owners decided which features; these are the details left open):*

  23. **The text of an `__asm__` outside a function starts in `.text`, is copied unchanged
      at its place in the source, and slopcc names its section again after it.** So the
      text does not depend on what stands before it, and a section it leaves open does not
      catch later code. GCC 16.2.1 at `-O1` and `-O2` writes all such texts
      first, before any function, the first one in `.text` and each later one in whatever
      section the text before it left open, and puts the code after them there too. At
      `-O0` it keeps the order of the source and writes each text into whatever section is
      open there (after `int d = 1;` that is `.data`), with no `.text` line before it. A
      character outside ASCII is refused, and a NUL (GCC ends the text at it without a
      word). Alternatives: (a) as now; (b) GCC's order at `-O2`, all texts first, and no
      section line between or after them; (c) GCC's way at `-O0`: the order of the source,
      in the section that happens to be open.
  24. **`__atomic_compare_exchange_n` finds its result by comparing** the value `cmpxchg`
      left in `%rax` with the expected one, instead of reading the zero flag: the two
      always agree, and the IR instruction has one result. Alternatives: (a) as now; (b) an
      instruction with two results, `sete` directly after `cmpxchg` (two instructions
      fewer).
  25. **`__atomic_add_fetch` and `__atomic_sub_fetch` are always `lock xadd`**, also when
      the result is not used. Alternatives: (a) as now; (b) `lock add` and `lock sub` for an
      unused result, as GCC writes (one instruction, more forms in the contract; 14l can
      still do it).
  26. **`__builtin_trap` is `ud2`, and the code after it is generated like any other.**
      The IR's `trap` does not end a block, so a function that ends in one still has its
      return code. Alternatives: (a) as now; (b) end the block there, as GCC, which treats
      the builtin as not returning.
  27. **A thread-local `m` operand of an `__asm__` statement is written `%fs:x@tpoff+N`**,
      as GCC writes it. A template that takes the operand's address instead of accessing it
      gets a wrong value without a diagnostic, as with GCC; slopcc does not read templates.
      No source has such an operand. Alternatives: (a) as now; (b) compute the address into
      a register first, `(%rcx)`, which is right for such a template too; (c) refuse it.
  28. **The same instructions for every accepted memory order**, because the x86-64 ones
      are already as strong as `ACQ_REL` (README §14 "Atomic builtins"); the IR keeps the
      order that was asked for, for 14l. GCC 16.2.1 writes the same. Alternatives: (a) as
      now; (b) drop the order in the analysis.

  *Known property and open question for the owners (recorded 2026-12-13, from the
  review of the later sub-items; no code change):* **a 128-bit shift branches on its
  count.** `shift128` (`slopcc/l128.c`) compares the count with 0 and with 64 and
  takes one of three paths, also when the count is a constant: two conditional jumps
  per shift. Measured: `fe25519_mul` in `slopcrypto/src/fe25519.c` has six `u128 >> 51`
  and slopcc's code for it has 12 conditional jumps (6 `jne`, 6 `jae`), where GCC 16.2.1
  (`-O0` and `-O2`) has none (`shrdq` with an immediate count). Every 128-bit shift in
  the sources has a constant count, so no branch depends on data today; a shift by a
  secret count would branch on the secret, and slopcrypto's constant-time branch audit
  (whose table holds GCC `-O2` counts) reports these branches on a slopcc build. Other
  128-bit operations also branch on their operands' values: division (the 64-bit fast
  path, then a compare in each of the 128 steps) and the conversions to floating types.
  Nothing here makes slopcc-built code constant-time, and no document may say so.
  Options: (a) leave it, with constant counts only in the sources; (b) fold a constant
  count at compile time (the path is chosen by slopcc: no branch, fewer instructions;
  no new instruction forms); (c) make every 128-bit shift branch-free: with s = n & 63
  and m = -(n >> 6) (all ones for 64 and above), `lo' = (lo >> s) | ((hi << 1) << (63 -
  s))`, `hi' = hi >> s`, then `lo = (lo' & ~m) | (hi' & m)` and `hi = hi' & ~m` (or the
  sign for `>>` of a signed value), and the mirror for `<<`; this needs only forms the
  assembler already has (`shlq`/`shrq`/`sarq %cl, %rax`, `andq`/`orq`/`xorq %rcx, %rax`,
  `notq`/`negq %rax`), about twice the IR operations of the taken path today, where
  GCC's `shrdq`/`shldq` with `cmov` would need forms the assembler does not have.
- **Why:** lowering `__int128` at once keeps the back end and the assembler contract
  almost unchanged (one new instruction for `__int128`, four for the builtins, one
  addressing form), and inline code keeps programs free of helper dependencies; frame
  slots for structures reuse the existing memory forms; the conservative reading of
  each open point matches GCC wherever the ABI matrix can tell.
- **Consequences:** every real source compiles (README §14 "Real sources"); calls to
  and from GCC-compiled code agree in every class (the ABI matrix); 14e's second
  acceptance test runs (`slopcc-libc-math`). The code is large and slow — 128-bit
  division is a loop of 128 steps, every structure goes through memory — which 14l is
  to improve. Unsupported: the refusals of README §14 "The border after 14f".

## D-145 — sloplibc and libc-test built by slopcc, slopas, sloparc and slopld alone (Stage 8 #14i)

*The number was given by the managing agent.*

- **Date:** 2026-12-13 · **Status:** agent decision inside the owners' decisions of
  D-095 (criterion 12, §1 item 24 and batch 8 answer 292.a on how "built with slopcc
  alone" is shown) and of D-140 to D-144 (inline structure copies, no `_Thread_local`,
  function sizes unchanged, slopas as D-142 and slopld and sloparc as D-141 record);
  the numbered choices below are the agent's and await the owners. The two design
  questions found here (A and B, end of this entry) were decided by the owners on
  2026-12-13 and implemented below this branch (14g and 14f). Revised the same day after
  the review of PR #212, which beat the first check 15 ways: choice 4 rewritten (fixed
  command forms and a replay of the build instead of a word-by-word search of the
  record), choices 5 and 7 revised, choices 8 to 12 and the observations added. Updated
  2026-12-19 for sloplibc's thread library (D-200, D-214): choice 7, the
  comparison of thread-local objects and the list `GCC_CALLS`; and for the owners'
  decision on `slopcc -c` of the same day: choice 2. Updated 2026-12-20: the time limits
  of `slopcc-libc-test`, after observation O2.
- **Problem:** sub-item 14i must build sloplibc's `start.o` and `libsloplibc.a`, in the
  default and the debug-allocator build, and libc-test against them, with slopcc's tools
  only, show that no other compiler, assembler, linker or archiver took part, run
  libc-test on the host and in QEMU, and compare the result with the GCC build.
- **Owners' rule applied (answer 292.a, relayed 2026-12-13):** the build runs in the
  normal build container with a tool list restricted to the slop tools and the
  non-compiler build tools, plus a check of the recorded compile and link commands.
- **Choice:** as README §15 describes, with these choices of the agent:
  1. **A second, parallel build.** D-095 and README §1 do not say how the slopcc build
     sits beside the GCC build. The conservative reading: its own tree `build/slop/`
     (`make slopcc-libc`), wired into `make check` (`slopcc-libc`,
     `slopcc-build-check-test`, `slopcc-libc-test`, `slopcc-libc-compare`,
     `slopcc-libc-compare-test`) and `make run-tests` (`run-test-libc-slopcc`,
     `run-test-libc-slopcc-debug`); the default GCC build, every existing target and
     every image stay as they were. Alternatives: (a) as now; (b) replace the GCC
     build of sloplibc, so that every component links the slopcc-built library (only
     after 14j and 14k, which build the rest and the UBSan builds); (c) one set of
     rules switched by a make variable (`TOOLCHAIN=slop`).
  2. **`slopcc -c` starts the `slopas` beside `slopcc`: decided by the owners**
     (2026-12-19, question 327, answer b, relayed by the project member who forwards the
     owners' decisions): "`slopcc -c` starts the `slopas` that lies in the same directory
     as `slopcc`." The question's reason: the owners' answer 305.a refused `-c` until
     `slopas` and `slopld` exist; they exist, but every build called two commands per
     file; "you decided on 6 December that slopcc drives the other tools, and this way no
     other `slopas` can be picked up".
     *History:* until then this was the agent's choice: `-c` stayed refused (D-140 choice
     1), because how the driver finds `slopas` was a design question of its own.
     Alternatives listed then: (a) refuse; (b) slopcc's own directory, the one chosen; (c)
     `PATH`; (d) an option naming it.
     *The slopcc build still runs two commands per C file* (`slopcc -S`, then `slopas`;
     for a `.S` file `slopcc -E -P`, then `slopas`): the six recorded forms of choice 4
     are unchanged, and using `-c` there is a question for the owners.
     **What the decision leaves open, the agent's choices, awaiting the owners**
     (README §15 "`slopcc -c`"):
     1. *slopcc's directory* is that of its own file as the kernel names it in
        `/proc/self/exe`, so a symbolic link to slopcc leads to the `slopas` beside the
        real file; without `/proc` `-c` fails. Alternatives: the directory of the name
        slopcc was started by (`argv[0]`, `AT_EXECFN`), which the caller controls.
     2. *The assembly and the object are files in memory* (`memfd_create`), handed to
        slopas as `/proc/self/fd/N`; nothing has a name in a directory, so nothing is to
        be removed, however slopcc or slopas ends. slopcc writes the output itself after
        slopas has succeeded, so a failing slopas leaves an existing output as it was and
        creates none. slopas's messages name `/proc/self/fd/N:LINE`; `-S` gives the text to
        look the line up in. Alternatives: a temporary file with a random name beside the
        output or in `/tmp` (left behind after a `SIGKILL`); slopas writing the output
        (a partly written file can stay when it is killed).
     3. *The output* follows `-S`: `BASE.o` in the current directory without `-o`, mode
        0644 less the umask, a device or an existing file written in place, `-o -` a file
        named `-`. Alternative: slopas's rules (0666 less the umask, regular files only).
     4. *Options:* what `-S` accepts (`-I`, `-D`, `-U`, `-o`); no other mode beside it, no
        `-P`, one input. Alternative: several inputs, as GCC takes.
     5. *`.S` and `.s` inputs are refused* (status 2): `.S` as in every mode but `-E`
        (D-214), `.s` with a pointer to slopas. `-S` still reads a `.s` file as C, as
        before. Alternative: `-c` assembles both.
     6. *Exit status:* 1 whenever slopas is missing, cannot run, ends with any status but
        0, is killed by a signal, or writes nothing, with a message naming it and the
        status or the signal; 2 stays for slopcc's own usage errors. Alternative: slopas's
        status passed on.
     7. *slopas gets an empty environment*, and slopcc sets `SIGCHLD` back to its default
        first (a caller that ignores it would hide slopas's status). Alternative: the
        caller's environment (slopas reads none).
  3. **The GCC build's `-I`, `-D` and `-U` options and nothing else** (`$(filter -I%
     -D% -U%,$(CFLAGS))`, plus each rule's own `-DSLOP_MALLOC_DEBUG=1` and
     `-Isloplibc/src`). GCC's other options are refused by slopcc ("unknown option")
     and stand for what slopcc always does (C17, freestanding, no default include
     directories, no stack protector, no PIE, no unwind tables) or for what it does not
     have (`-O2`, warnings, `-MMD`, `-ffile-prefix-map`: slopcc writes no paths).
     Without `-MMD` an object depends on every header of sloplibc, slopinit, sloplog
     and libc-test and on `slopcc` and `slopas`. Alternatives: (a) as now; (b) slopcc
     accepts GCC's options and ignores them; (c) slopcc writes make dependencies.
  4. **How the restriction is made and shown** (`scripts/slopcc-build.py`,
     `scripts/slopcc-libc.mk`, README §15 steps 1-9). The build has a makefile of its
     own, run with make's built-in rules off, `env -i`, a `PATH` of symbolic links to
     `mkdir` and the four tools only, in a process group of its own (killed when make
     ends), with every command make hands to a shell recorded through
     `SHELL=scripts/slopcc-record.sh`. The check then (a) hashes the source directories
     (below) and the tools before and after; (b) requires `toolbin` unchanged and finds no forbidden
     name through it; (c) holds every recorded command to six fixed forms (README §15;
     since 14j asked for it, 2026-12-13, the `slopld` form takes zero or more
     `--wrap=NAME`, `NAME` a C identifier, between `-Map=FILE.map` and `-o`, for links
     such as `slopsh-fault-test` that the GCC build makes with `-Wl,--wrap=...`; this
     does not widen the guarantee: `--wrap` changes only which symbol a reference
     resolves to inside a slopld link of recorded inputs, and the replay runs the same
     words, so the program is still exactly what slopld makes of them), read as
     shell words over a character set without quoting, expansion, globs or operators,
     with outputs below `build/slop/` and inputs from earlier commands; (d) replays the
     recorded tool commands itself into a fresh directory and requires every file
     below `build/slop/` to be byte-identical to the replay's, and nothing more or
     less. (d) carries the guarantee (choice 8); (a)-(c) make the record mean what it
     says. **Which files are hashed** (since the maintainer's review of `c71a9d34`,
     2026-12-13, following the fix they asked for: hash only the repository's own files,
     by "`git ls-files` plus untracked non-ignored files, or the source directories"):
     the source directories, `SLOPB_SOURCE_DIRS` = `sloplibc slopinit sloplog
     tests/sloplibc scripts` (the build's sources, headers, makefile and check; 296
     files on 2026-12-13), passed as `--source-dirs`. Until then (a) hashed every file
     of the tree but `build/` and `.git/`, ignored directories included, so a write
     into another agent's worktree below `.claude/worktrees/` during the build failed
     the check. To keep the check's purpose (nothing the build can read changes
     unnoticed), the replay (d) now runs from `build/slop.src`, a copy of the files
     below the source directories and nothing else: a file the build read anywhere
     else, by a relative path, an `-I` path or an `#include` (a header with only
     macros leaves no trace in `slopcc -E`'s line markers, so those cannot show it), is
     missing there and the replayed command fails; the makefile, which make reads and
     the replay does not, must be below a source directory; a symbolic link below one
     fails the check. Why not `git ls-files`: it needs git and a `.git` (a source tarball
     has none; in a worktree `.git` is a file naming the main checkout's, so in a
     container that does not mount that one at its own path git fails), it leaves out ignored files the build may read (an
     `-I` into `external/` passes the forms' path rule), and what it lists depends on
     local excludes (`.claude/worktrees/` is ignored only through the main checkout's
     `.git/info/exclude`). The source directories need nothing but the tree, and the
     copy makes "read" and "hashed" the same set. Left outside (choice 8): a source
     that names a file by an absolute path (`#include "/..."`), which the replay reads
     as the build did. The ELF audit runs outside the restricted build (it compiles nothing; it
     is Python and `readelf`). slopcc, slopas, slopld and sloparc themselves are built
     by GCC before, outside it (self-hosting is 14m). Alternatives: (a) as now; (b) the
     first version (the main Makefile under the restricted `PATH`, each word of each
     recorded command matched against forbidden names, outputs checked by path): the
     review beat it 15 ways; (c) the recorder hashes each output right after its slop
     command (simpler, but a later write before the hash, or a command the record does
     not show, goes unseen); (d) a container or test VM without GCC (D-095 item 24's
     first wording; answer 292.a chose the container).
  5. **What counts as a forbidden name.** The rule: every name under which GCC,
     binutils or LLVM install a C compiler or preprocessor, an assembler, a linker, an
     archiver or a program that writes object files, with any target prefix
     (`x86_64-linux-gnu-`, `llvm-`) and any version suffix (`-16`): `gcc`, `cc`,
     `c89`, `c99`, `cpp`, `as`, `gas`, `ld`, `ar`, `ranlib`, `ld.bfd`, `ld.gold`,
     `ld.lld`, `lld`, `gold`, `gcc-ar`, `gcc-ranlib`, `clang`, `clang-cpp`, `tcc`, `g++`,
     `c++`, `cc1`, `collect2`, `llvm-mc`, `llc`, `objcopy` (27; `llvm-objcopy`,
     `llvm-ar` and `llvm-as` by the prefix). With the fixed forms of choice 4 these are
     a second net only: no recorded command can name any program but the six forms'.
     They are used where the forms do not reach: `toolbin` must hold none, and `command
     -v` through the build's `PATH` must find none of them nor any program of this
     host's `PATH` with such a name (43 probed in the dev container on 2026-12-13; the
     number depends on the host). They are no longer matched against the words of
     commands, which flagged paths such as `tests/slopcc/as/` and options such as
     `-DMODE=as`. Alternatives: (a) as now; (b) the owners' six names only.
  6. **The QEMU suites boot libc-test of both slopcc builds** (two initramfs images,
     `build/slopcc-libc-test-initramfs.cpio` and `-debug-`), since the plan's row asks
     for both builds in QEMU; the GCC build boots only the default one (and its UBSan
     build). Alternatives: (a) as now; (b) the default build only, like the GCC suites.
  7. **What the comparison with the GCC build compares** (`slopcc-libc-compare`,
     README §15): per object the global symbols and their kinds, the undefined symbols,
     the sizes of global and block-scope static objects, file-scope static objects by
     name as their section's kind (data, read-only data, `.bss`) and size, the initial
     contents of every named object in data, read-only data and `.bss` (a `.bss` object
     as that many zero bytes without relocations, so `static int x = 0;` in `.bss`
     equals `static int x = 0;` in `.data`; over the names of both sides, so an object
     on one side only is a difference; since the maintainer's review of `c71a9d34`,
     2026-12-13: until then `static int x = 7;` against `static int x;` compared equal,
     the sizes being the same and `.bss` objects not compared) (bytes, and at each
     relocation its type and its target read as the named object and offset it points
     into or, for an unnamed constant such as a string, its bytes), GCC's local
     functions; per archive the members in order and an index listing the members in
     the same order with the same symbols each; per program the linked members and the
     global symbols; slopas against GNU as on slopcc's own assembly (`as_elf.py`'s
     comparison: sections, contents, symbols, relocations, not byte identity; an object
     with a difference is not counted as equal). Not compared: function sizes (slopcc
     writes none; the owners keep it so), code and unnamed read-only data (no
     optimisation yet), the contents of block-scope statics (the names do not pair
     GCC's `NAME.N` with slopcc's `.LsN`), the order of one member's symbols in an
     archive index (each object's symbol table order), the totals of `.data` and
     `.bss` (GCC `-O2` aligns arrays above 16 bytes to 32, slopcc to the ABI's 16).
     Allowed differences, each counted or listed: GCC's switch tables and clones of
     local functions; slopcc's read-only block-scope statics GCC folds away, only as
     the list `FOLDED` names them (2 today); slopcc's local functions GCC lacks, as
     either never referenced in slopcc's assembly (observation O1) or called there and
     inlined by GCC (which the comparison cannot tell from a function the source lacks,
     code not being compared). **Added 2026-12-19 with the thread library** (the agent's
     choice, awaiting the owners): thread-local objects (`.tdata`, `.tbss`) are compared
     like the others, by size, section and contents; until then the comparison passed
     over them. And one more difference is allowed, by name: GCC's object of
     `sloplibc/src/netdb.c` calls `memset` to zero `struct slop_addr
     addresses[MAX_ADDRS] = {0}`, which slopcc zeroes in place (D-140 choice 3: slopcc's
     output calls nothing the source does not call). The list `GCC_CALLS` holds that
     object and that name; the comparison fails if the same call appears in another
     object, if another name is missing in this one, if the listed difference is no longer
     there, or if the source's text names `memset` itself (a lost call could then hide
     behind the entry); four cases of `slopcc-libc-compare-test` hold it to that.
     Alternatives for it: (i) as now; (ii) accept `memset` and `memcpy` as GCC's own calls
     in every object (a lost call of either would go unseen); (iii) slopcc calls `memset`
     above some size (D-140 choice 3, alternative (b)). The other differences the thread
     features bring (the initial-exec form GCC uses for an `extern` thread-local object,
     `lock add` for `lock xadd`, where a file-scope `__asm__` stands) are in code, which is
     not compared, and need no allowance. Alternatives: (a) as now; (b) compare code too (only
     meaningful once slopcc optimises, 14l); (c) pair block-scope statics by their
     order in the source and compare their contents.
  8. **What the record sees and what the check guarantees.** The record holds what
     make hands to a shell: every recipe line and every `$(shell ...)`. It does not
     hold the programs those commands start (the six forms start none but the tools,
     which start nothing) nor make's built-ins (`$(file ...)`, `$(info ...)`), nor
     anything a command hides from it. The guarantee rests on the replay: when the check
     passes, every file below `build/slop/` is exactly what the hashed slopcc, slopas,
     sloparc and slopld make from the unchanged source tree with the recorded commands,
     and every recorded command is one of the six forms. Where the line is: the check
     runs in the same account as the build, so a build can still run a foreign tool
     whose output does not reach `build/slop/` (undetected and without effect on what
     is used), read a file outside the tree named by an absolute path in a source
     (`#include "/..."`: the forms keep absolute paths out of commands, and the replay
     from the copy of the source directories reads the same file), change and restore a source between the hashes so that no output shows
     it, leave a process outside make's process group that changes files after the
     check (`verify`, choice 10, catches that before use unless `.built` is rewritten
     to match), and, with root's rights (CI's `make check (root)` job), change the
     host's own programs or the check itself. A build that controls its own make
     process cannot be proven honest from inside beyond its outputs. Alternatives: (a)
     as now; (b) run the build as a separate, unprivileged user, or in a container
     whose only programs are the tools (D-095 item 24's first wording), which moves
     the line further.
  9. **The inner build runs serially with none of the outer make's options**
     (`env -i` drops `MAKEFLAGS`: no `-j`, `-k`, `-n`, no `V=1`), so the record is in
     make's serial order; the replay compiles and assembles in parallel itself. On
     2026-12-13 the build, replay and audits took 24 s in the dev container.
     Alternatives: (a) as now; (b) pass the outer `-jN` on (the jobserver's descriptors
     do not survive `env -i`; an explicit `-j` count would have to be chosen).
  10. **No target trusts a stale stamp.** `build/slop/.built` holds the SHA-256 of
      every checked file; `slopcc-libc-test`, `slopcc-libc-compare`, the two initramfs
      images and the ELF audits first run `scripts/slopcc-build.py verify`, which fails
      if any file below `build/slop/` changed, appeared or went away. Alternatives: (a)
      as now; (b) rerun the whole check before each use (twice the time per target).
  11. **Negative tests in `make check`.** `slopcc-build-check-test` (52 small builds of
      `tests/slopcc/buildcheck/`, among them every attempt of the review, 12
      `--wrap` cases and four of the source directories (a write below an ignored
      directory passes; a source changed, a header read outside the source
      directories, and that header changed by the build fail), each
      required to fail with the message of the check meant for it and checked to have
      really run) and `slopcc-libc-compare-test` (16 pairs, 23 since 2026-12-19, of small builds of
      `tests/slopcc/libccompare/`, one difference each). Their C fixtures are `NAME.c.in`
      (and `s.S.in`), like the run-test corpus, so the analyzer and the every-source
      suites (`slopcc-diff`, `slopcc-parse`, `slopcc-sema`, `slopcc-codegen-sources`) do
      not take them for project sources. With each check of
      `slopcc-build.py` disabled in turn (15 mutants) the first test fails; it did not
      notice two of them until two cases were added (a command substitution inside a
      `-D` option, slopas on assembly no recorded slopcc wrote). Alternatives: (a) as
      now; (b) only the matcher's self-test, as before the review.
  12. **The new targets' place in `make check`:** beside the other slopcc build targets,
      after `slopas-diff`, like `slopcc-libc-test` and `slopcc-libc-compare` (while
      questions A and B were open CI did not reach them; since their decision
      `slopas-diff` passes). Alternatives: (a) as now; (b) before `slopas-diff`.
  13. **The slopcc build after every default-build target** (asked by the managing
      agent from 14j, 2026-12-13): `make run-tests` and `make check` stop at the first
      failure, so a failure of the slopcc build must not stand before a result of the
      default (GCC) build. `make run-tests`: `run-test-libc-slopcc` and
      `run-test-libc-slopcc-debug` were 4th and 5th of 33 suites, before 28 suites of
      the default build; they are now 32nd and 33rd, after the last UBSan suite. `make
      check`: of its 115 targets the slopcc build's are the last six, 110th to 115th (`slopcc-libc`,
      `slopcc-libc-test`, `slopcc-libc-compare`, `slopcc-build-check-test`,
      `slopcc-libc-compare-test`, `slopcc-libc-repro`), after `slopas-diff`,
      `slopas-fuzz`, `slopld-diff`, `slopld-test`, `sloparc-test` and `slopld-fuzz`,
      which test the tools rather than the slopcc build; but `repro-check`, 54th, also
      built and compared the slopcc build (since the first round), so a failure there
      would have stopped `make check` before the 55 targets between it and the slopcc
      build's own. Its slopcc
      part is now `slopcc-libc-repro` (`scripts/tests/slopcc-repro-test.sh`: two clean
      slopcc builds of sloplibc, byte-identical), last in `make check`; `repro-check` is
      again the default build's alone. Alternatives: (a) as now; (b) the slopcc part
      kept in `repro-check` (one pair of builds instead of two, about five minutes less
      in the emulated container, but a slopcc failure stops `make check` early).
- **Observations about slopcc's code (14d, 14f), not changed here:**
  - O1. slopcc emits every static function of the headers a file includes, called or
    not: 188 such functions in the 104 objects, 138 of them `slop_syscall0` to
    `slop_syscall5` (`sloplibc/arch/x86_64/slop_syscall.h`). The cost is object size;
    the comparison counts them apart from the functions GCC inlined.
  - O2. Until 14f's review round a copy of a small constant size (a structure copy, a
    `__builtin_memcpy`) was a `rep movsb`. In the debug allocator's
    `debug_poison_check` (`sloplibc/src/malloc-debug.h`), which reads every word of
    every freed block on every allocator call, each 8-byte word cost about 43
    instructions and a `rep movsb` of 8: one default run of the debug-allocator
    libc-test took 71.9 s under `qemu-x86_64` against 14.5 s for GCC `-O0` and 6.7 s
    for GCC `-O2` (the default builds: 4.5 s, 2.6 s, 2.0 s). D-144 choice 15 made such
    copies up to 16 bytes plain loads and stores; after the merge of that round the
    slopcc debug run takes 33.2 s (GCC `-O0` 14.4 s, GCC `-O2` 6.6 s).
    CI booted the debug build in QEMU (KVM) in 34 s of its 60 s limit before that change,
    in 9 s on `c71a9d34` after it, and in 12 to 30 s since the thread library
    (2026-12-20). The host runs take longer: next item.
  - O3. An intermittent failure of the local environment, not of slopcc: in 2 of 9
    debug-allocator runs under `qemu-x86_64` in the dev container (one slopcc, one GCC
    `-O0`) and in 1 of the reviewer's 5, three `getcwd` checks of libc-test failed;
    reruns of the same binary in the same directory passed. `getcwd` is a direct
    system call.
- **Time limits of `slopcc-libc-test` (2026-12-20; D-191's rule applied, no new
  choice):** D-191 gives each build `scripts/tests/libc-test.sh` runs a limit per run by
  D-081's rule: 4 times the slowest run measured on the slowest supported host, rounded up
  to 30 s, at least 60 s. It was written before the slopcc build came in, so the tags
  `slopcc` and `slopcc-debug` fell to the 60 s of unlisted builds, and CI killed correct
  `slopcc-debug` runs (exit 124; the memory-limited run in both `make check` jobs of three
  heads of 2026-12-20, in one job all four long runs). Measured on that host, the
  D-070 test VM, with the script's commands, every run passing (README §15 has the table):
  `slopcc` at most 29.3 s, 4 x 29.3 = 117.2 -> **120 s**; `slopcc-debug` 666.7 and 625.0 s
  in the memory-limited run, 4 x 666.7 = 2,666.8 -> **2,670 s**. The limits of GCC's four
  builds and `RUN_TIMEOUT=N`, which overrides every run, are as before;
  `make libc-test-limits` pins all of it. **Cost:** one hung `slopcc-debug` run is now
  reported after 44.5 minutes instead of one, and three of them would reach the 120
  minutes of a CI job first. O2 is the reason for the long runs (unoptimised code in
  `debug_poison_check`), so 14l's optimisation should be followed by a new measurement.
- **Design questions A and B, decided by the owners (relayed 2026-12-13):** both came
  up when the run-test corpus of 14d and 14f met slopas on this branch: `slopas-diff`
  refused two of its 626 inputs; no real source reaches either.
  A. **Line length** (`tests/slopcc/run/longnames.c.in`, a 70,008-byte `.globl` line;
     slopas refused lines over 65,536 bytes, D-142 choice 22, while slopcc writes names
     of any length, D-140). Decision: "slopas accepts lines of any length up to its
     existing input size limit; there is no separate line limit." Implemented on
     `stage8-14g-slopas` (`064f9307` tests, `f5bca6d2` fix: `AS_MAX_LINE` removed,
     buffers sized from the longest line; D-142), merged here in `b0c3c971`.
  B. **32-bit address registers** (`tests/slopcc/run/asm.c.in`: `leal 1(%1), %0` with
     an `int` operand made slopcc write `leal 1(%ecx), %eax`, which slopas refused).
     Decision: "in `__asm__`, slopcc refuses a register narrower than 64 bits used as
     an address register, with a clear error; the run test uses a 64-bit operand;
     slopas gets no 32-bit addressing." Implemented on `stage8-14f-slopcc-abi`
     (`5a8a9e06` tests, `3fa50a55` fix in `slopcc/lasm.c`; `run/asm` passes
     `"r"((long)i)` and gets `leal 1(%rcx), %eax`; D-144), merged here in `8bf65b36`.
  With both merged `slopas-diff` passes on all 626 inputs (2026-12-13, dev container:
  "626 inputs (596 from gcc -S, 2 .S files, 28 code generator programs): 626 objects
  the same"), so the targets after it in `make check` (choice 12) are reachable.
- **Why:** the parallel build proves criterion 12.4 for sloplibc without touching the
  build every image depends on; an empty environment with an explicit list of tools is
  what the owners chose. The review showed that a record can be trusted only as far as
  each command in it is understood, and that a build can always hide a command from
  its own record; so the record is held to forms whose effect is known, and the
  guarantee rests on the outputs: every file must be what slopcc's tools make of the
  sources when the check runs them itself.
- **Consequences:** `make check` builds sloplibc and libc-test a second time with
  slopcc's tools and replays that build (24 s in the emulated container), runs the two
  negative tests, runs libc-test on the slopcc build and compares it with the GCC
  build; `make run-tests` boots two more images. 14i counts as accepted only once a CI
  run has run `slopcc-libc-test` and `slopcc-libc-compare` and they passed; the first
  CI run on the head that merges the decisions of A and B is the one that can show it.
  The UBSan builds stay on GCC (14k), and so does every other
  component (14j).

## D-149 — Every other C component and the components' C test programs built by slopcc's tools (Stage 8 #14j)

*The number was given by the managing agent: first D-147, renumbered D-149 on
2026-12-13 because PR #219 had already taken D-147 (D-146 is PR #214's, D-148 PR
#220's).*

- **Date:** 2026-12-13 · **Status:** agent decision inside the owners' decisions of
  D-095 (criterion 12, §1 item 24, batch 8 answer 292.a) and of D-140 to D-145 as
  they stand (inline structure copies, no `_Thread_local`, function sizes unchanged,
  "built with slopcc alone" shown by D-145's driver: a `PATH` of `mkdir` and the four
  slop tools, six fixed command forms and a replay of the build); the numbered choices
  below are the agent's and await the owners. Revised the same day after the review of
  PR #217 and after 14i moved to `scripts/slopcc-build.py`: choices 3, 4, 7, 8 and 10
  rewritten, choices 11 to 14 and open question B added, open question A given the
  measured stack sizes. Revised again after 14i's `a31fba92` (the `slopld` form takes
  `--wrap=NAME`; 14i's QEMU suites after the default build's; `slopcc-libc-repro` apart
  from `repro-check`): open question B resolved, choices 9, 11 and 13 updated.
  Renumbered from D-147 and merged with 14i at `c71a9d34` (D-145's questions A and B
  decided; `slopas-diff` passes, so CI's `make check` can reach the slopcc targets).
  Merged with 14i at `8abbcb82`, after the maintainer's review of `c71a9d34` (14i's
  stricter comparison and its source directories, 14g's review fixes): choice 8
  rewritten (the reasons of the 9 `FOLDED_GLOBAL` statics, which carry their section
  kind and size now, and the contents check), choice 10 gains the source directories.
  Revised on 2026-12-19: choices 1 and 4 and open question A are owners' decisions now
  (questions 328.d, 330.b and 329.b), choice 15 names what the build leaves out
  (question 338.a), and choices 8 and 9 follow what `main` added, merged through 14i at
  `b7cd2e63`, `fe3d369e`, `e5a650c1`, `873de1d0` and `281ae914`. Question C (the
  suites' time limits) added, and answered on 2026-12-20 by D-081 and D-191.
- **Problem:** sub-item 14j must build slopbox, slopsh, slopinit, sloplog, slopcrypto,
  slopuser, slopnet, slophello and their C test programs with slopcc's tools only, and
  show that each component's suite, and the QEMU suites that boot them, pass with those
  binaries.
- **Choice:** as README §17 describes: 14i's build (`scripts/slopcc-build.py` with
  `scripts/slopcc-libc.mk`, `build/slop/`) extended, not a new one; the GCC build and
  every image stay as they were and stay the default. The agent's choices:
  1. **The components' suites run in a CI job of their own (owners' decision of
     2026-12-19, question 328.d).** One target, `make slopcc-components-test`, runs every
     host suite of the slopcc build (README §17 lists them), and the job `make
     slopcc-components-test` of `.github/workflows/ci.yml` runs it on every pull request,
     set up like the other jobs (same runner, container, packages and time-out). It leaves
     out three slopsh tests, named with the reason in one list, `SLOPSH_SLOPCC_LEFT_OUT`
     in the Makefile (open question A); the suite prints each one as `LEFT OUT`, and a
     name in the list that is no test of the suite fails it. `make check` is as it was.
     The first run passed in 8 min 24 s (2026-12-19, README §17); the second failed in
     four suites on their time limits (question C). Each suite prints its run time
     and result in one line (`suite-time:`, `scripts/tests/suite-time.sh`).
     *As first recorded, the agent's choice until then:* the components' suites are not
     part of `make check`. Run once more on the
     slopcc build they take about 16 minutes in the emulated dev container (README §17
     "Results"), against the managing agent's limit of about 10. So they are a
     separate target, `make slopcc-components-test` (one `*-slopcc` target per suite);
     `make check` keeps 14i's `slopcc-libc`, which now builds and checks every
     component, and `slopcc-libc-compare`, which now compares every component; the five
     QEMU suites are in `make run-tests` (choice 11). Alternatives: (a) as now; (b) all
     of them in `make check`; (c) a fast subset in `make check` (slopbox, slopinit,
     logfwd, slopnet, the parser and resolver tests, slopgfx: about 30 s together) and
     the rest separately; (d) a CI job of its own running `slopcc-components-test`.
     *14k's numbers (2026-12-13, the same dev container, recorded by 14k's agent; not
     a decision):* the UBSan host suites on the slopcc build, `make
     slopcc-components-ubsan-test`, take about 1,151 s (19 minutes; the GCC build's
     same suites about 192 s), most of it `passwd-test` (534 s), libc-test's two UBSan
     modes under `qemu-x86_64` (185 s), `slopuser-auth-test` (148 s),
     `slopcrypto-test` (100 s) and `slopuser-test` (85 s); with 14j's suites both
     targets together take about 35 minutes. What `make check` gains with 14k: the
     slopcc build grows from 849 to 1,585 recorded commands and took 172 s in all
     (driver, replay and audits), `slopcc-libc-compare` 57 s with the GCC side up to
     date; `make run-tests` gains four boots with the GCC UBSan suites' deadlines
     (D-150 choices 16, 17). CI runs natively on x86-64, where these times will be
     shorter; none was measured there. The three UBSan suites added in 14k's second
     review round add about 110 s on the slopcc build (`slopsh-fuzz` stops at its 90 s
     budget; loaded host).
  2. **The suites are reused as they are.** Four needed the smallest parametrising
     change, each an environment variable whose default is the old behaviour:
     `SLOPSH_SPAM` (`tests/slopsh/test_slopsh.py`: the real `spam` for one completion
     test, a Rust program that 14j does not build, taken from the GCC build),
     `JOURNAL_FUZZ_BINS`, `SLOPCRYPTO_TEST_BINS` with `SLOPCRYPTO_TEST_ARCHIVES`, and
     `SLOPUSER_AUTH_TEST_BUILDS` (each names which of the normal and UBSan builds to
     check; the slopcc build has no UBSan builds until 14k). Alternatives: (a) as now;
     (b) copies of the suites for the slopcc build.
  3. **`slopnet-parser-test` and `resolv-test` are built as normal programs.** The GCC
     build makes them only with UBSan traps, linked with `libsloplibc-ubsan.a`; the
     slopcc build compiles the same sources with the same `-I`/`-D` options without
     instrumentation (14k) and links them with the plain `libsloplibc.a`. What this
     loses: the GCC fuzzers put every other input at an odd address so that UBSan traps
     a misaligned access, and UBSan traps shift and signed-overflow undefined
     behaviour; the slopcc builds check none of that, only the parsers' results. The
     comparison compares their objects with GCC's UBSan objects (symbols and statics
     only) and not the programs. Alternatives: (a) as now; (b) leave them out until
     14k. *Changed on PR #218 (14k) by D-150 choice 15: since then they are UBSan
     programs in the slopcc build too.*
  4. **slopcrypto's branch audit takes a second, reviewed list for slopcc's objects
     (owners' decision of 2026-12-19, question 330.b).** The audit itself is described in
     D-094 and D-110 (docs/slopcrypto/DECISIONS.md); GCC's table is unchanged.
     `scripts/tests/slopcrypto-branches-slopcc.txt` has the same columns and, below each
     function, one line per conditional jump with its instruction and the condition it
     tests; `make slopcrypto-test-slopcc` passes it as `SLOPCRYPTO_BRANCH_LIST`. The list
     is exact: another number of jumps, another instruction at one of them, a function
     that is gone, or a callee that is neither listed nor allowed fails. It has 61
     functions and 84 jumps. Each jump was reviewed by the agent on 2026-12-19: its two
     compared values were followed back through slopcc's assembly to constants, arguments,
     loop counters or call results, and compared with the source. They test loop counters
     against public bounds, constant shift counts (51 or 64), argument pointers against
     NULL, the public exponent, a message length modulo 16, an overflow flag that is
     always 0 for a private key, and results. **Seven of them test a result computed from
     the private key** (marked `VERDICT`: one in `check_private_key`, four in
     `slop_p256_public_key`, two in `slop_p256_ecdh`): whether the key is in [1, n - 1]
     and whether the result is the point at infinity. Both are computed with masks, are
     reported to the caller as the function's result and are the same for every valid key;
     D-110 treats them as public, and GCC's table accepts the same tests in the two public
     functions.
     **What this says and what it does not:** it is a review of the jumps in the output of
     today's slopcc for the functions the audit covers, nothing more. slopcc makes no
     promise about the timing of its code, timing was not measured, and loads, divisions
     and instruction times were not looked at. **Known limits:** the check compares the
     number and the kind of the jumps, not their conditions, so a change that keeps the
     instructions (a shift count that becomes secret, say) is not noticed; the functions
     must be reviewed again when their source or slopcc's code generation changes. The
     agent's choice, awaiting the owners: (a) as now; (b) also a digest of each listed
     function's disassembly, so that any change of the output fails until it is reviewed
     (every change of the code generator would then need the whole review again).
     *As first recorded, the agent's choice until then:* the branch audit fails on the
     slopcc build and is reported, not changed. `scripts/tests/slopcrypto-test.sh` checks the branches
     and calls of the secret-handling functions against a table of GCC `-O2` counts (32
     problems on the slopcc build). The causes, per function (README §17 has the
     table): slopcc expands every `unsigned __int128` shift into two branches on the
     shift count (`count & 127` against 0, `count` against 64), so `fe25519_mul`'s 12
     jumps are its six `>> 51` shifts and `bn_add`, `bn_sub`, `bn_less_than` and
     `bn_mont_mul` gain the same pairs for `>> 64`; slopcc does not inline (`load_le32`,
     `cmov`, `add_round_key`, `mix_columns`, `ge25519_identity`, `load_le64`,
     `store_le64` appear as unlisted calls, and their loops as extra branches); and it
     compiles `?:` and comparisons to a branch. Every one of these branches tests a
     loop index, a constant shift count or a public result (key valid or not, a NULL
     argument, a decode result); none tests a secret. Checked by the reviewer of PR
     #217 jump by jump against the sources, and by the agent for the shifts: only
     `slopcrypto/src/bignum.c` and `fe25519.c` use `__int128`, and every one of their
     128-bit shifts is by a constant (64 or 51). **Known limit:** a 128-bit shift by a
     secret count in future slopcrypto code would branch on the secret in slopcc's
     code. Nothing here says that the slopcc-built crypto is constant time; the audit
     failing is the right result. The code generator was not changed. Alternatives:
     (a) as now: the audit fails on the slopcc build, which matters only when the
     slopcc build replaces GCC's; (b) a second, reviewed table for the slopcc build;
     (c) the audit for the GCC build only; (d) wait for 14l; (e) a branch-free 128-bit
     shift in the code generator (a 14f change).
  5. **The QEMU suites are the GCC suites on other images.** They boot images made by the
     GCC build's image scripts from `build/slop/bin`: `run-test-slopcc` (as
     `run-test`), `run-test-slopinit-slopcc`, `run-test-login-slopcc`,
     `run-test-slopnet-slopcc`, `run-test-stage6-system-slopcc`. At first they kept the
     GCC suites' deadlines, by the managing agent's ruling; since 2026-12-20 five of the
     seven slopcc suites have their own by D-081's rule (question C).
     `run-test-images-test` compares each suite's boot command with its
     default twin's (2026-12-20): `run-test-slopinit-slopcc` had missed the
     `UNEXPECTED_PATTERN` that `main` gave the twin.
  6. **`journal-fuzz-debug`'s 90-second limit stays.** The first version of 14j saw
     the slopcc build of that program need about 175 s for the suite's 10,000 cases:
     it spends its time in the debug allocator's re-check of every freed block's
     poison (`sloplibc/src/malloc-debug.h`), whose 8-byte `__builtin_memcpy` slopcc
     compiled to `rep movsb` (D-145 observation O2). With D-144 choice 15 (copies up to
     16 bytes as loads and stores), merged from 14i, it takes 38 s in the suite and
     31 s alone (GCC's: 5 s and 4 s), the same 1,424 records, and `journal-fuzz-slopcc`
     passes (2026-12-13). The limit was not changed. Alternatives as choice 5.
     *Since 2026-12-19:* CI's second run of the job went over that limit on a slower
     runner; question C, which gives the slopcc build 600 s.
  7. **The test-hook check runs outside the restricted build.** The GCC build runs
     `scripts/check-no-test-hooks.sh` on `slopuser`, `login` and `passwd` (they must
     not contain the test hooks). It needs `grep`, `sort` and `tr`, which are not on
     the driver's `PATH`, and it is not one of the six fixed forms; so it runs after
     the build, like the ELF audits, on the verified files of `build/slop/bin`
     (`$(BUILD)/.audit-slopb-slopuser`, `-login`, `-passwd`). This also keeps it away
     from a weakness of the script that the review of PR #217 found: it ignores the
     status of its pipeline, so a `grep` that cannot run reports "no test-only hooks"
     with status 0. (`main` fixed that on 2026-12-20: the script fails closed now; the
     choice stays.) Alternatives: (a) as now; (b) `grep` and `tr` on the restricted `PATH`, as
     the first version of 14j did (it needs a seventh form).
  8. **The comparison allows GCC `-O2` effects only by name.** Besides 14i's allowed
     differences, each effect the components show is listed object by object in
     `tests/slopcc/libc_compare.py`: calls to `memset` or `memcpy` only GCC's objects
     make (14i's `GCC_CALLS`, below), symbols only
     slopcc's objects reference from local functions GCC removed (`DROPPED_REFS`:
     `sh_options` from the header's static inline `sh_option` in 23 slopsh objects,
     `chown` from the dead `undo_home` path in the two slopuser test builds), file-scope
     statics only slopcc's objects keep (`FOLDED_GLOBAL`, 9 named statics in 6 objects,
     each with its section kind and size in slopcc's object), and block-scope statics
     moved to read-only data or removed (`MOVED_STATICS`, `REMOVED_STATICS`, one each in
     `tests/slopuser/auth-test.o`). Why GCC `-O2` keeps none of the 9:
     `static const char *program` (`slopuser/main.o`, `login.o`, `passwd.o`,
     `slopuser-test/main.o`, `passwd-test/passwd.o`; data, 8 bytes) is never written, so
     GCC puts the string's address into each use and drops the pointer;
     `static int standard_fd_guard[3]` (`slopuser/passwd.o`, `passwd-test/passwd.o`;
     data, 12 bytes) is written (`passwd.c` line 124) and never read, so GCC removes it
     and its stores; `static const struct rfc5903_case rfc5903_p256` and `rfc5903_p384`
     (`tests/slopcrypto/slopcrypto-test-pubkey-ec.o`; read-only data, 56 bytes each,
     seven string pointers) are read only member by member, so GCC puts each member's
     string address into its use and drops the structures. (The first version of this
     choice called all 9 "`const` in its source"; `standard_fd_guard` is not, and
     `program` is a pointer to `const`, not a constant.) An effect in another object,
     with another name, or for `FOLDED_GLOBAL` of another section kind or size or on
     GCC's side, fails; an entry no compared object uses fails too, so a listed static
     that GCC keeps again, or that slopcc no longer has, fails as an entry that no
     longer applies. `tests/slopcc/libc_compare_test.py` has a negative case for each
     list and, for `FOLDED_GLOBAL`, the cases below. Alternatives: (a) as now; (b)
     general rules (the first version: any `memset` only GCC calls, any extra static);
     (c) compare only what 14i compared and leave the components to their suites.

     **What `main` added (2026-12-19; the agent's choice, awaiting the owners).** Six
     new entries, each for one object. `GCC_CALLS`: `memset` in `slopgfx/desktop.o`,
     `peer.o`, `seat.o` and `tests/slopgfx/lifecycle.o` (GCC clears the structures their
     sources initialise or assign, such as `*d = (struct desktop){...}`, with a call)
     and `memcpy` in `tests/slopinit/service-test.o` (whole structures are assigned,
     `changed = base`); slopcc does both in place and calls neither (D-140 choice 3).
     `FOLDED`: the 16-byte `static const char *const default_paths[2]` of
     `slopfetch/info.o`, whose two addresses GCC puts into the assignments that read
     them. 14j's own list of such calls, `O2_CALLS` (5 slopsh objects), is gone: its
     entries are in `GCC_CALLS`, which also requires that the source does not name the
     function and that slopcc's object does not refer to it. The cases `call-elsewhere`,
     `call-stale`, `call-other`, `call-in-source` and `constant-static` of
     `libc_compare_test.py` cover both lists. Alternatives: (a) as now; (b) any `memset`
     or `memcpy` only GCC calls, unnamed, which would hide a call slopcc drops.

     **The initial-contents check skips `FOLDED_GLOBAL`'s statics** (since the merge of
     14i at `8abbcb82`; the agent's choice, awaiting the owners). 14i's stricter
     comparison (`b002531d`, from the maintainer's review of `c71a9d34`) compares the
     initial contents of named objects over the names of both sides, so an object on
     one side only is a difference. On 14j's objects it failed exactly on the 9 statics
     above in their 6 objects: each is in slopcc's object only, so there is nothing to
     compare its contents with. The check now leaves out a static that `FOLDED_GLOBAL`
     took out of the same object (listed for that object, with that section kind and
     size, in slopcc's object only) and counts it apart: 380 named objects with the same
     initial contents and 9 more only in slopcc's object (2026-12-13). This is the same
     list applied to the new check, no new allowance, as 14i treats its own constant
     block-scope statics (`FOLDED`): those are not named objects, so the contents check
     never sees them, and they are matched by section kind, size and count, an unused
     or changed entry failing. Cases in `libc_compare_test.py` (written and run before
     the change, which made `folded-listed` pass and kept the others failing):
     `folded-listed` (passes, the static counted apart), `o2-folded` and
     `folded-unlisted-gcc` (an unlisted static only in slopcc's object, only in GCC's),
     `folded-wrong-object` (a listed name in an object the list does not name it for),
     `folded-kind` and `folded-size` (the listed name as read-only data, as 16 bytes:
     before the change these failed only through the contents check, so skipping by name
     alone would have let them through), `folded-both-sides`, `folded-gcc-side` and
     `folded-missing` (a stale entry). Alternatives: (a) as now; (b) compare slopcc's
     contents of each listed static with its initialiser in the source (a new
     mechanism).
  9. **More than the plan's list is built:** slopgfx and its test, the stage 6 test
     programs, `resolv-test` and the slopnet parser test, because they are the
     remaining C programs of the build and the boots of choice 5 need some of them.
     `slopsh-fault-test` is built with the GCC link's four `--wrap` symbols (open
     question B, resolved). `main` has since added `slopfetch`, `slopbox-find-race-test`
     and `thread-fault` (linked with `--wrap=slop_thread_clone --wrap=free
     --wrap=read`); all three are built too (2026-12-19), with the host suites
     `slopfetch-test-slopcc` and `thread-fault-test-slopcc` (the race test runs inside
     `slopbox-test`), and since the second merge of that day `login-tty-survivor`, whose
     only suite is the QEMU boot `run-test-login-termios` of the GCC build; like `main`'s
     other new QEMU suites it has no slopcc twin. Alternatives: (a) as now; (b) only the list of the plan's
     row.
  10. **The build is 14i's driver, not a build of 14j's own.** The components' compile
      rules and links are added to `scripts/slopcc-libc.mk` and the programs' inputs
      passed to it as make variables (`SLOPB_PROGRAMS`, `SLOPB_LINK_<name>`), so
      `slopcc-build.py` checks every command against its six forms and replays the
      whole build. The inner make is serial (about 1.5 minutes for all 849 commands on
      the last run). Since 14i hashes only its source directories and replays from a
      copy of them (D-145 choice 4, `bcda9582`), 14j adds every directory its recorded
      commands read to `SLOPB_SOURCE_DIRS`: each compiled source's directory and each
      `-I` directory, by top directory (`slophello slopcrypto slopuser slopbox slopgfx
      slopnet slopsh` and `tests/slopcrypto tests/slopuser tests/stage6 tests/slopinit
      tests/sloplog tests/slopbox tests/slopgfx tests/slopnet tests/slopsh`, besides
      14i's five). With 14i's five alone the replay failed (135 "No such file or
      directory"); with all of them it reproduced the 589 files from 486 hashed and
      copied files. Alternatives: (a) as now; (b) a second driver run for the
      components.
  11. **The slopcc QEMU suites run after every default-build suite in `make
      run-tests`.** `run-tests` is serial and stops at the first failure; a slopcc
      failure placed early would hide the GCC results, as CI run 49061844335 showed.
      `scripts/tests/run-tests-order-test.py` (in `make check`) checks the order for
      all seven slopcc suites: 14i moved its `run-test-libc-slopcc` and `-debug` there
      too (`73fead34`), so the test has no exception. Alternatives: (a) as now; (b) the
      slopcc suites in a target of their own.
  12. **The suites run in `build/slop-run/`, not in `build/slop/`.** The suites write
      reports, logs and scratch files below `$BUILD`; inside `build/slop/` that would
      change the files the driver verified, and `slopcc-build.py verify` would fail
      afterwards. `build/slop-run/` links `bin`, `lib` and `obj` to `build/slop/`, and
      every suite's target runs `verify` first. Alternatives: (a) as now; (b) the
      suites write into `build/slop/` and verify ignores their files.
  13. **The components' reproducibility is checked by 14i's `slopcc-libc-repro`, not
      by `repro-check`.** Following 14i's arrangement (D-145 choice 13),
      `scripts/tests/slopcc-repro-test.sh` builds the slopcc build twice, now with
      `slopcc-components-images`, and compares `libslopcrypto.a`, every program of
      `slop/bin` (at least 34 besides libc-test) and the five images; it is the last
      target of `make check`, so a failure of the slopcc build stops no default-build
      check, and `repro-check` is the default build's only. It needs `fakeroot` for the
      stage 6 image, like `repro-check`. Since 2026-12-19 the floor is 38 programs.
      Alternatives: (a) as now; (b) the programs only.
  14. **`run-login-slopcc`**, an interactive boot of the login image like the GCC
      build's `run-login`, because `run-test-login-slopcc` uses the same image.
      Alternatives: (a) as now; (b) no interactive target.
  15. **What the slopcc build leaves out is named, not built (owners' decision of
      2026-12-19, question 338.a).** Earlier versions of these documents said that every
      C test program is built by slopcc's tools. These are not; GCC alone builds them:
      - `malloc-debug`, and `malloc-test` with its helper `malloc-test-probe`: they test
        sloplibc's allocator (`malloc-debug-run`, `malloc-test-run`). 14i's plan row asks
        for libc-test and 14j's for the other components and their suites, so neither
        added them.
      - `sandbox-probe`: a C helper in the test images of SPAM's build sandbox. Those
        suites test a Rust program, and the slopcc build has no Rust programs.
      - the C parts of the Rust tests and of the optional Rust package:
        `tests/sloplibc/rust-abi.c`, `tests/rust/native-init.c`,
        `tests/rust/optional-init.c` and `rust-port/platform.c`, for the same reason.
      - every UBSan build (14k).
      Nobody tried to build these programs with the four tools, so no refusal is the
      reason. One would not link today: slopld does not accept the `R_X86_64_DTPOFF64` of
      `optional-init.c` (README §12); slopcc compiles it. **The four tools themselves (`slopcc`, `slopas`, `slopld`,
      `sloparc`) and their tests and fuzzers are built by GCC in 14j**; slopcc compiling
      itself is 14m.
- **Open questions (A and B are resolved, C is open):**
  - **A. slopsh's nesting limits with a small stack (owners' decision of 2026-12-19,
    question 329.b): slopsh's tests run on the `-O1` build.** 14l runs them there, all of
    them (D-151 choices 28 and 29). On the unoptimised build `test_deep_recursion_through_nested_bodies`,
    `test_eval_and_dot_nesting_with_a_small_stack` and
    `test_nesting_limits_with_a_small_stack` are left out of `slopsh-test-slopcc`
    (choice 1), with a note that names the `-O1` suite; the GCC build runs them
    as before. *As first recorded:* Three slopsh tests run the shell
    with a 1 MiB stack and expect its documented nesting limits to be reached with a
    diagnostic; the slopcc-built slopsh overflows the stack first (`SIGSEGV`). Not a
    miscompilation: slopcc gives every value a frame slot of its own (no slot reuse,
    no register allocation until 14l), so the frames of slopsh's recursive parser and
    evaluator are large (`sh_p_compound` 1,200 bytes against GCC `-O2`'s 104 and GCC
    `-O0`'s 64; `parse_top` 7,088 against GCC `-O0`'s 6,240). Measured (minimum stack
    per case, by bisection): GCC `-O2` needs 40 KiB to 720 KiB, GCC `-O0` 68 KiB to
    944 KiB, so GCC `-O0` passes all three tests at 1 MiB; slopcc needs 512 KiB for the
    nested-`if` cases (which pass) and 1,440 to 6,656 KiB for the failing ones (1,440
    for `. ./self`, 3,328 to 3,648 for the function and recursion cases), linear in the
    depth. The `eval` nesting case needs 6,656 KiB, 6.5 MiB (the agent's own bisection:
    passes at 6,694 KiB, fails at 6,630; GCC `-O2` passes at 765 KiB): 81% of Linux's
    8 MiB default. Options: (a)
    wait for 14l; (b) frame-slot reuse in the code generator now (a 14d change); (c)
    accept it as a known limit of the slopcc build until 14l.
  - **B. `slopsh-fault-test` needs `--wrap` (resolved).** *Resolved by 14i's widened
    `slopld` form (`a31fba92`, D-145 choice 4): the slopcc build links it with
    `--wrap=close --wrap=sh_dup --wrap=setsid --wrap=fork` and compiles
    `fd-faults.c`; its five slopsh tests pass on the slopcc build. As first recorded:* The GCC build links it with
    `--wrap=close --wrap=sh_dup --wrap=setsid --wrap=fork` (the fault-injection
    wrappers in `tests/slopsh/fd-faults.c`). D-145's fixed `slopld` form has no
    `--wrap`, and widening the forms is not the agent's to decide, so the slopcc build
    neither builds it nor compiles `fd-faults.c`, and the five slopsh tests that run
    it end in an error on the slopcc build because the program is missing (README
    §17). Options: (a) a `slopld` form with
    `--wrap=SYMBOL...` (what 14i's handoff, README §7, suggests: a seventh form in
    `check_command` with a negative case; the managing agent ruled that 14j does not
    widen the forms without the owners); (b) leave it out and accept those failures; (c) a test change
    so the fault shell needs no `--wrap` (a slopsh test change); (d) the GCC-built
    fault shell for those tests (mixes the builds).
  - **C. Four suites' time limits against slopcc's unoptimised code (answered on
    2026-12-20 by D-081 and D-191; no new decision).** The second run of `make
    slopcc-components-test` (2026-12-19) failed in `journal-fuzz-slopcc`,
    `slopcrypto-test-slopcc`, `slopuser-test-slopcc` and `passwd-test-slopcc`, each on a
    fixed limit that guards against a hang and is set for GCC's `-O2` code; so did the
    fourth, while the first, third and fifth passed. Not a miscompilation and not a hang:
    without a limit every step ends with the right result, and `slopcrypto-test` and
    `journal-fuzz-debug` are the same files, byte for byte, as in the run that passed.
    slopcc's code needs 6 (the journal records) to 50 times (the crypto vectors) GCC's
    time there, and CI's runners differ by about 3 times. The project's rule covers it: a
    deadline is 4 times the slowest time measured on the slowest supported host, rounded
    up to 30 s for a whole run (at least 60 s) and to 5 s for password steps (D-081), and
    each build has its own (D-191). Measured on the D-070 test VM, each step three or four
    times (README §17 "Time limits" has every value):

    | Limit | GCC's builds, unchanged | Slowest | 4 x | slopcc's build |
    |---|---|---|---|---|
    | `JOURNAL_FUZZ_TIMEOUT`, a run | 90 s | 142.6 s | 570.4 | 600 s |
    | `SLOPCRYPTO_TEST_TIMEOUT`, a run | 120 s | 296.9 s | 1,187.5 | 1,200 s |
    | `SLOPUSER_TEST_STEP_LIMIT`, one hash and a 1 s wait for the lock | 15 s | 81.6 s | 326.4 | 330 s |
    | `PASSWD_TEST_STEP_LIMIT`, the same | 15 s | 81.7 s | 326.8 | 330 s |
    | `PASSWD_TEST_STOP_LIMIT`, two hashes until the stop under the lock | 20 s | 125.8 s | 503.1 | 505 s |
    | `SLOPLOG_TEST_POLL_LIMIT`, a poll for a record | 10 s | 4.0 s | 15.98 | 20 s |
    | `SLOPLOG_TEST_QUERY_LIMIT`, one `sloplog` | 5 s | 1.32 s | 5.27 | 10 s |
    | `SLOPSH_TEST_RUN_LIMIT`, one run of the shell | 5 s | 3.73 s | 14.91 | 15 s |

    Each script reads its limit from the variable, whose default is the old limit; the
    `*-slopcc` targets pass theirs, and `NAME=N` still overrides them. `make
    component-limits-test` pins both builds' limits. No test or check changed and nothing
    joined the left-out list. The last three limits belong to suites that never failed on
    CI; their steps break the rule in the VM. Every other limited step of the slopcc
    build's host suites holds it there. **Cost:** a hang in one of these steps is reported
    after up to 20 minutes instead of 2, inside the job's 120 minutes. 14l's `-O1` build
    should be followed by a new measurement.

    *The QEMU suites, the same day:* D-081 is the rule for QEMU deadlines, so the slopcc
    images get theirs from TCG runs on the D-070 host (README §17 has every time). GCC's
    images keep their deadlines, and so do `run-test-slopcc` (6 s) and
    `run-test-slopnet-slopcc` (14 s) with 60 s:

    | Suite | GCC's build, unchanged | Slowest | 4 x | slopcc's build |
    |---|---|---|---|---|
    | `run-test-libc-slopcc`, the boot | 60 s | 19 s | 76 | 90 s |
    | `run-test-slopinit-slopcc`, the boot | 120 s | 34 s | 136 | 150 s |
    | `run-test-libc-slopcc-debug`, the boot | 60 s | 214 s | 856 | 870 s |
    | `run-test-login-slopcc`, the whole run | 360 s | 868.74 s | 3,475 | 3,480 s |
    | `run-test-stage6-system-slopcc`, each boot | 180 s | 492.35 s | 1,969.4 | 1,980 s |
    | a password step of these two | 25 s | 89.58 s | 358.3 | 360 s |

    `run-test-images-test` names both builds' values and fails if either changes alone.
    **Cost:** a hang in the console login is reported after up to 58 minutes, in a Stage 6
    boot after 33, in a password step after 6; one of them fits in the job's 120 minutes.

    **Known limitation, not observed:** `passwd-test` requires a wrong password to take at
    least 1.4 s longer than a right one, which shows `passwd`'s 2 s delay, so the two
    hashes it compares may differ by 0.6 s at most. One hash took 4.7 and 13.6 s on two CI
    runners and 56 to 81 s in the D-070 VM with slopcc's code; there a spread of 0.6 s
    between two hashes is possible, and the check could fail without a defect. No run has
    failed on it. The test is unchanged.
- **Why:** extending 14i's build keeps one mechanism and one check for "built with
  slopcc alone"; reusing the suites unchanged is the only way the result means "the
  suite passes"; keeping the long runs out of `make check` follows the limit the
  managing agent set and leaves the trade to the owners.
- **Consequences:** `make check` builds every C component a second time with slopcc's
  tools and compares it with the GCC build; `make run-tests` boots five more images
  after all the others; `make slopcc-components-test` runs every host suite on the
  slopcc build. On 2026-12-13 every suite gave the same result on both builds except
  two (choice 4, open question A), the
  parser and resolver fuzz counts (the tests' unspecified evaluation order, README
  §17; fixed in `main` since, the counts are equal) and the timings; no bug of 14d to 14h was found and no component source
  needed a change.

## D-150 — slopcc's trap-on-undefined-behaviour instrumentation (Stage 8 #14k)

*The number was given by the managing agent: first D-146, renumbered D-150 on
2026-12-13 because PR #214 had already taken D-146 (D-147 is PR #219's, D-148 PR #220's,
D-149 14j's).*

- **Date:** 2026-12-13 · **Status:** agent decision (engineering design inside the
  owners' decisions of D-095, D-140, D-143 and D-144: no runtime library for the
  sanitizer, the checks trap; structure copies stay inline; no `_Thread_local`;
  function sizes in objects unchanged; what slopcc emits stays assemblable by the
  assembler of 14g); the numbered choices below are the agent's and await the owners.
- **Problem:** sub-item 14k must give slopcc the checks the project's `UBSAN_FLAGS`
  (`-fsanitize=undefined,float-cast-overflow -fsanitize-trap=all`) ask of GCC, so that
  the UBSan trap builds can be built with slopcc, exact about C17 (no trap on defined
  behaviour, no undefined behaviour of a checked kind left untrapped), with every
  sanitizer option slopcc does not implement refused (README §16).
- **Options considered:** where to put the checks: in the analysed tree (one more pass
  over every expression form) against in the lowering to IR, at the operation each
  check guards (chosen: the lowering already knows each operation's IR type, its
  operands' values and whether an lvalue is accessed or only its address taken). How
  to trap: a `ud2` after every check (one per check: larger) against one trap block
  per function that every failing check jumps to (chosen, choice 6). Signed overflow
  of 32 and 64 bits: compares on the operands before the operation against the
  processor's overflow flag after it (chosen: `jo`, exactly the C condition for `+`,
  `-`, `*` and unary `-` of the promoted type); 128 bits are tested on the halves.
- **Choice:** as README §16 describes, with these choices of the agent:
  1. **An undefined operation on constants traps when it is evaluated.** slopcc's sema
     folds only defined operations; one that is undefined (`0x7fffffff + 1` in an
     automatic variable's initializer, where no constant expression is required) is
     evaluated at run time like any other expression (D-113), and the check traps
     there. GCC folds `+`, `-` and `*` overflow of constants silently (with a warning)
     and so does not trap, but traps the constant shifts, divisions, negation and
     conversions (`tests/slopcc/ubsan/constant.c.in` has each beside GCC's outcome).
     Alternatives: (a) as now (exact by C17 6.5p5: the behaviour is undefined when the
     expression is evaluated); (b) fold `+`, `-`, `*` with wrap-around like GCC (would
     need sema to fold an undefined operation, against D-113).
  2. **GCC's rule for trailing array members.** An index of an array member that is
     last in its structure (or any member of a union) is not checked when the object
     holding it is reached through a pointer (`p->a[i]`, `(*p).a[i]`, `p[k].a[i]`, and
     such a member nested at the end of such an object), where storage may follow it (a
     pre-C99 "struct hack"); it is checked when the object is declared or is a value
     (`gtr.a[4]`, `f().a[4]`). This is what GCC 16 does with its default
     `-fstrict-flex-arrays=0` (GCC's documentation: flexible array members and arrays
     like them are not instrumented), measured case by case in `bounds.c.in`.
     Alternatives: (a) as now; (b) check every array of known size (strictest by C17,
     which never allows indexing past a declared bound, but traps code GCC accepts);
     (c) never check trailing members (misses `gtr.a[4]`).
  3. **The options are accepted as GCC spells them, for the two items of `UBSAN_FLAGS`
     only.** `-fsanitize=` takes a comma-separated list of the items `undefined` and
     `float-cast-overflow` (also as separate options); each item also works alone and
     selects its own checks (`-fsanitize=float-cast-overflow -fsanitize-trap=all`
     gives the float-to-integer checks only, as with GCC); `-fsanitize-trap=all` is
     required with any of them (slopcc has no runtime library); every other
     `-fsanitize=` item and every other sanitizer option (`-fno-sanitize=...`,
     `-fsanitize-recover`, `-fsanitize-trap=undefined`, `-fsanitize-coverage`,
     `-fsanitize-undefined-trap-on-error`, ...) is a usage error naming it.
     `-fsanitize-trap=all` alone selects nothing, as with GCC. The options are accepted
     in every mode; only `-S`, `--dump-ir` and, since 14i's `slopcc -c` was merged
     (2026-12-20), `-c` generate checks. Alternatives: (a) as
     now; (b) accept the single items (`shift`, `bounds`, ...) and `-fno-sanitize=` to
     select checks (more to test, no user); (c) accept `-fsanitize=undefined` without
     `-fsanitize-trap=all` as trapping anyway (silently different from GCC).
  4. **Pointer overflow is wrap-around of the address.** Neither compiler knows the
     object an arbitrary pointer points into; like GCC, `p + n` (also `p - n`, `p[n]`,
     `&p[n]`, `++`, `--`, `+=`, `-=`, and a member's offset from a pointer base) traps
     when the sum, with n read as a signed byte offset (the element count times the
     size, modulo 2^64), wraps around the address space. `NULL + n` for n > 0 does not
     wrap and is not trapped (GCC does not trap it in C either), though C17 6.5.6p8
     makes it undefined. Alternatives: (a) as now; (b) also trap null plus a nonzero
     offset (stricter than GCC); (c) treat a scaled offset beyond 2^63 as overflow
     (GCC does not).
  5. **A `_Bool` load traps unless the byte is 0 or 1** (GCC's `-fsanitize=bool`). By
     the System V ABI a `_Bool` holds only 0 or 1, so any other byte is a trap
     representation (C17 6.2.6.1p5) and reading it as a `_Bool` is undefined; a `_Bool`
     bit-field holds one bit and is never checked. Alternatives: (a) as now; (b) no
     check (GCC's `bool` would be missing).
  6. **One trap block per function.** Every failing check of a function jumps to one
     block holding `ud2`, laid out after the function's last block; the block after a
     check is the one where the operation is defined, so the path where nothing is
     wrong falls through. Alternatives: (a) as now (smaller); (b) a `ud2` right after
     each check (a failing check is then identified by its address; larger code).
  7. **An object only located is not checked.** `&*p` (C17 6.5.3.2p3: neither
     operator is evaluated), the decay of `*p` to a pointer, `&p[i]` (the address
     `p + i` is still checked for wrap-around) and a structure or array expression whose
     value is discarded are not null- or alignment-checked; `&p->m` is (the member
     access needs an object, and GCC checks it). Alternatives: (a) as now; (b) check
     every lvalue through a pointer (traps `&*p`, which C17 defines).
  8. **The checks GCC's `-fsanitize=undefined` lists that slopcc does not implement**,
     each for the reason README §16 gives: `return` and `enum` (GCC checks them in C++
     only; in C neither is undefined where the callee or the load could tell),
     `object-size` (needs the object-size analysis of an optimiser; none before 14l),
     `vla-bound` (no variable length arrays, `__STDC_NO_VLA__`), `nonnull-attribute`
     and `returns-nonnull-attribute` (slopcc refuses those attributes and no source
     uses them), `vptr` (C++). Alternatives: (a) as now; (b) `object-size` after 14l.
     The owners' acceptance row for 14k (README §2, fixed by §1 item 29) asked for a
     case program for `return`; the owners dropped it on 2026-12-19 (below).
  9. **Address differences and comparisons are checked like any other use of an
     address.** `&m[i][0] - &m[0][0]`, `&a[i] - &a[0]` and `&a[i] == &a[0]` trap
     when the index is out of the range `&` allows (`&m[3][0]` with `int m[3][4]`:
     `m[3]` designates an element that does not exist). GCC traps the same addresses
     wherever they are used as values (stored, compared with another pointer, passed,
     the end pointer of a loop), but its front end folds a difference or comparison of
     two addresses within one array into a number before it checks the index, so
     there it does not trap. Alternatives: (a) as now (one rule, exact by C17
     6.5.2.1p2 and 6.5.6p8); (b) leave the index of an address that is subtracted or
     compared unchecked, like GCC's folding (misses undefined behaviour, and depends
     on the expression's form).
  10. **An address constant from a constant pointer is not checked.** Where only the
      address is taken (`&`, an array that decays) of a designator built from an
      integer constant converted to a pointer with members and constant indexes only
      (`&((struct s *)0)->m`, `&((struct s *)0)->a[5].x`, `(*(struct s *)1).m`: an
      address constant, C17 6.6p9, the `offsetof` idiom), nothing in it is checked
      (null, alignment, bounds, wrap-around), as GCC folds it. An access through such
      a pointer is still checked, and so is a designator with a variable index
      (`&((struct s *)0)->a[i]` traps; GCC does not). Alternatives: (a) as now; (b)
      check it (C17: `->` on a null pointer is undefined, but GCC accepts the idiom
      and sloplibc's `offsetof` is `__builtin_offsetof`); (c) also leave designators
      with variable indexes unchecked, as GCC does (needs a notion of "folded by
      GCC" that slopcc does not have).
  11. **Static initializers are constant expressions.** A floating constant out of
      the range of a bit-field or an integer object in a static initializer is a
      compile-time error in slopcc (D-113: an undefined operation is not a constant),
      with or without the checks; GCC warns (`-Woverflow`) and stores a saturated
      value. No trap is possible either way. Alternatives: (a) as now; (b) accept it
      and store what GCC stores (an undefined conversion folded to a value).

  Choices 12 to 20 (added 2026-12-13 with the UBSan builds of the slopcc build, after
  14j was merged; README §16 "The UBSan builds and suites of the slopcc build"):

  12. **The `slopcc -S` form of 14i's driver takes `UBSAN_FLAGS`, and only there.**
      `scripts/slopcc-build.py` accepts the two words
      `-fsanitize=undefined,float-cast-overflow -fsanitize-trap=all`, both, in that
      order, directly after `-S`, and no other `-f` word; it counts those commands as
      `slopcc -S UBSAN_FLAGS`. The words are fixed in the driver: a change of the
      Makefile's `UBSAN_FLAGS` makes the slopcc build fail until the driver follows.
      `slopcc-build-check-test` has one passing and eleven failing cases for it. Since
      the review of 14k's part 2 the form is also tied to the output path: with the two
      words it writes below `DIR/obj/ubsan/` and only there, without them never there
      (two more failing cases), so an uninstrumented object cannot be recorded as a
      UBSan one, and the replay cannot reproduce such a swap. Alternatives: (a) as now;
      (b) the two words anywhere among the options; (c) any sanitizer options slopcc
      accepts; (d) a second driver run for the UBSan builds with a form of its own;
      (e) the form without the path rule, leaving the swap to the comparison (choice
      18) alone. Since the merge of 14j at `b242a074` the rule holds with 14i's replay
      from a copy of the source directories: the case `ubsan-read-outside` (a UBSan
      compile below `obj/ubsan/` that reads a header outside them) fails through the
      replay; 71 cases.
  13. **`.S` files are preprocessed without the sanitizer options.** The GCC build
      passes `UBSAN_FLAGS` when it assembles sloplibc's `.S` files for the UBSan
      library, where they change nothing; the slopcc build's `-E -P` form takes no
      sanitizer option, so the UBSan `start.o` and the other `.S` members are
      preprocessed as the plain ones are. Alternatives: (a) as now; (b) the two words
      on the `-E -P` form too (a second widening that changes no output).
  14. **What is not built (the owners' decision of 2026-12-19, question 332.a; it was
      the agent's choice until then).** The owners: the compiler's own tools, the
      allocator's test programs and the three Rust test programs stay outside the slopcc
      UBSan build; GCC's build covers them. Read from the Makefile on 2026-12-20: GCC
      links 36 programs with UBSan objects, the slopcc build 22 of them (the 20 C UBSan
      programs, `slopnet-parser-test` and `resolv-test`). The 14 outside are exactly:
      - the compiler's own tools, 9: `slopcc-ubsan`, `slopas-ubsan`, `slopld-ubsan`,
        `sloparc-ubsan` and their fuzzers `slopcc-pp-fuzz`, `slopcc-parse-fuzz`,
        `slopcc-sema-fuzz`, `slopas-fuzz`, `slopld-fuzz`;
      - the allocator's test programs, 2: `malloc-test-ubsan`,
        `malloc-test-ubsan-debug` (`malloc-debug-ubsan`, the probe of the debug
        allocator, is not one of them: the slopcc build has it);
      - the Rust test programs, 3: `sloptls-test-ubsan`, `sloptls-trace-ubsan`,
        `spam-https-test-ubsan`.
      History, the agent's reasons of 2026-12-13: 14j builds none of the toolchain;
      rustc, not slopcc, compiles the Rust programs; `malloc-test.sh` checks its four
      builds and the Rust program as one, so running the UBSan pair alone needs a larger
      change of that suite. The alternatives not taken: (b) also the malloc-test pair,
      with a builds variable in `malloc-test.sh`; (c) also the toolchain; (d) link the
      Rust programs' rustc objects against the slopcc-built `libsloplibc-ubsan.a`
      (named by the review of part 2).
  15. **`slopnet-parser-test` and `resolv-test` become UBSan programs in the slopcc
      build, as in the GCC build.** D-149 choice 3 built them from plain objects until
      14k; now they are compiled with `UBSAN_FLAGS` and linked with
      `libsloplibc-ubsan.a`, as the GCC build does, so 14j's suites that run them run
      what the GCC targets run, and the comparison compares their programs too (its
      `UBSAN_ONLY` exception is gone). This changes a choice of 14j's that awaits the
      owners. Alternatives: (a) as now; (b) keep 14j's plain builds and add UBSan builds
      under other names; (c) keep 14j's plain builds only.
  16. **The UBSan suites follow 14j's arrangement.** One `*-ubsan-slopcc` target per
      suite, run in `build/slop-run/` and told the slopcc build's programs through the
      suites' existing variables (added: `MALLOC_DEBUG_BUILDS` in
      `malloc-debug-test.sh`, default `plain ubsan`, and, in the review round,
      `USERDB_FUZZ_BINS` and `CONFIG_FUZZ_BINS`, choice 20); `make
      slopcc-components-ubsan-test` runs them alone and is not part of `make check` (about
      19 minutes in the dev container, about 21 with the three suites the review round
      added: `slopsh-fuzz-ubsan-slopcc`, `userdb-fuzz-ubsan-slopcc`,
      `config-fuzz-ubsan-slopcc`; D-149 choice 1, which is with the owners);
      `make check` keeps building, verifying and comparing everything (`slopcc-libc`,
      `slopcc-libc-compare`). Alternatives: as D-149 choice 1.
      Since 2026-12-20 the suites are in 14j's `SLOPCC_HOST_SUITES`, so the CI job `make
      slopcc-components-test` (the owners' decision 328.d, D-149 choice 1) runs them too,
      each with a `suite-time:` line, and their work directory is `build/slop-ubsan/`
      instead of `build/slop-run/`, because a suite and its UBSan twin now run side by
      side and may use the same files (`journal-fuzz-test.sh` removes and rewrites its
      corpus). `slopsh-test` and its twin run together after all the others, as in `make
      check`. The agent's choice, awaiting the owners. Alternatives: (a) as now; (b) a
      CI job of their own (a fifth runner, and the slopcc build made once more); (c) one
      directory, each twin after the other (longer).
  17. **The UBSan QEMU suites are the GCC UBSan suites on the slopcc build's images**
      (D-149 choice 5's rule), with deadlines of their own by D-081's rule since 2026-12-20
      (the second open question below; until then the GCC suites': 60, 120, 660 and 270 s).
      They boot images made by the GCC build's image scripts from `build/slop-bin-ubsan/`,
      the slopcc build's counterpart of `build/bin-ubsan/` (outside `build/slop/`,
      which `verify` checks); they are the last four suites of `make run-tests`.
      CI run 49100100593 on `195c207e` booted all four under KVM far inside the first
      deadlines (libc-test 1 s of 60 s, slopinit 13 s of 120 s, the console login's whole
      run 109.31 s of 660 s, the two-boot suite 21.90 s and 62.06 s of 270 s). Since
      2026-12-20 `run-test-images-test` (D-149 choice 5) compares each of the four with the
      GCC suite of its name without `-slopcc`. Alternative: the GCC suites' deadlines, which
      slopcc's code exceeds by the rule.
  18. **The comparison accepts GCC's `-O2` effects in the UBSan objects by name, as
      in the plain objects.** 14j's lists (D-149 choice 8) are extended with each entry
      under its `ubsan/` path, except three effects GCC's UBSan objects do not show
      (the array `four_p` folded in `fe25519.o` and `standard_fd_guard` in both builds of
      `passwd.c`); an unused entry still fails. Since the review of part 2 it also
      checks, per object, that every UBSan object whose GCC build has a trap
      instruction (`ud2` in `objdump -d`) has one in slopcc's assembly (an object
      compiled without the flags has the same symbols as an instrumented one), and, per
      program, that the same objects are linked (the maps' `LOAD` lines, relative to
      each build), so a plain object linked where GCC links the UBSan one fails (of the
      232 UBSan objects GCC instruments 196, all of them instrumented by slopcc too;
      slopcc instruments 28 more, whose checks GCC's optimiser removes or never emits,
      README §16 "Which UBSan objects carry checks"; 8 have none in either);
      `ubsan-trap` also checks `slopnet-parser-test` and `resolv-test` (choice 15).
      After the merge of 14j at `b242a074` the copied `FOLDED_GLOBAL` entries also
      take 7 statics of the UBSan twins out of the initial-contents check, by object,
      section kind and size, as D-149 choice 8 does for the 9 of the plain objects; the
      comparison passed unchanged, and three cases (`folded-ubsan-listed`, `-kind`,
      `-size`) show the twin entries hold (36 cases).
      Alternatives: (a) as now; (b) separate, written-out lists for the UBSan objects;
      (c) compare only the plain objects; (d) for the traps, compare per function
      (GCC inlines checked helpers, so 57 functions have a check only in GCC's object,
      found by the reviewer; a per-function rule needs a list of them).
      On 2026-12-20, with 14j's new entries: the `memset` GCC calls by itself to zero an
      array or structure is allowed in ten UBSan objects, each by name as in the plain
      object of the same source (`GCC_CALLS`: `netdb.o`; slopsh's `complete.o`,
      `input.o`, `main.o`, `parse.o`, `script.o`; slopgfx's `desktop.o`, `peer.o`,
      `seat.o` and `lifecycle.o` of its test); `call-elsewhere`, `call-stale`,
      `call-other` and `call-in-source` of the negative test hold the rule, and its
      passing UBSan case needs the `netdb.o` entry. The entries for `chown` in the two test builds of
      `slopuser/db.c` are gone (GCC's UBSan objects keep the reference), so five
      effects, not three, are left out of the copy; slopinit's service test and
      `slopfetch` have no UBSan build. The agent's choice, awaiting the owners.
  19. **`slopcc-libc-repro` covers the UBSan files**: the UBSan `start.o`, the three
      UBSan archives, the UBSan programs and the four UBSan images of two clean builds.
      Since the review of part 2 the programs of `build/slop/bin` (besides `libc-test`
      and `libc-test-debug`) must be exactly the Makefile's `SLOPB_ALL_PROGRAMS` (54),
      each byte-identical, where it counted at least 54 before. Alternatives: (a) as
      now; (b) the plain files only; (c) a minimum count.
  20. **`userdb-fuzz` and `config-fuzz` run only the UBSan libc-test on the slopcc
      build** (`userdb-fuzz-ubsan-slopcc`, `config-fuzz-ubsan-slopcc`, through
      `USERDB_FUZZ_BINS` and `CONFIG_FUZZ_BINS`, whose defaults keep the GCC targets'
      three builds), as `malloc-debug-ubsan-slopcc` runs only the UBSan build: the plain
      `libc-test` and `libc-test-debug` are 14j's builds, which 14j runs through
      neither suite. Run on the slopcc build with all three, `userdb-fuzz` fails: the
      plain `libc-test-debug` exceeds its 90 s (second open question). Alternatives:
      (a) as now; (b) all three builds in the slopcc targets (fails on that budget under
      Rosetta, CI unknown); (c) plain-build targets of their own for 14j.

  Choices 21 to 27 (added 2026-12-20, when 14j brought the thread library and D-200's
  thread features; the agent's, awaiting the owners). The rule for each: the checks of
  this decision as written, no new kind of check. GCC 16.2.1's behaviour was measured
  (`tests/slopcc/ubsan/thread.c.in`):

  21. **The pointers of the six `__atomic_*` builtins are checked for null and
      alignment** right before the access, and so is the expected value's pointer of
      `__atomic_compare_exchange_n`: the builtin accesses the object its pointer
      designates, as `*p` does, and a null or misaligned one is as undefined. The
      addition of `__atomic_add_fetch` and `__atomic_sub_fetch` is not checked: like
      C17's `atomic_fetch_add` (7.17.7.5p3) it wraps silently for signed types too. GCC checks none of these pointers (a
      null one is a SIGSEGV, a misaligned one passes). Alternatives: (a) as now; (b) no
      check of the pointers, as GCC (a misaligned atomic access would go unnoticed); (c) also check the
      addition (would trap on defined programs).
  22. **An `_Atomic` object read or assigned through an lvalue is checked like any
      other object of its type**: null, alignment, and the byte of an `_Atomic _Bool`.
      GCC turns `*p` of an `_Atomic` type into its atomic builtin before it places the
      checks, so it misses the pointer and the `_Bool` there, but checks `p->a` and the
      arithmetic on the value. Alternatives: (a) as now; (b) as GCC.
  23. **A `_Thread_local` object is a declared object**: its address is never tested;
      its indexes, its arithmetic and its `_Bool` loads are checked as a static
      object's are. GCC does the same. Alternative: (b) no check on thread-local
      objects (misses undefined behaviour GCC catches).
  24. **`__builtin_thread_pointer` is not checked**; its value is an ordinary pointer,
      checked when it is used. GCC does the same. Alternative: (b) test it for null
      (it never is one after sloplibc's start-up).
  25. **`__builtin_trap` is no check**: `ud2` with and without the options, as GCC. So a
      SIGILL in a UBSan build may be the program's own trap. The IR has one `trap` for it
      and for the checks; it does not end a block (D-144 choice 26), but a function's
      trap block may end in it. Alternative: (b) two IR operations.
  26. **`__asm__` at file scope is copied as it is**, with no check, as GCC and as 14f's
      `__asm__` statements (whose operands, being C expressions, are checked).
      Alternative: none that C could express.
  27. **Two of 14j's arrangements hold for the UBSan twins**: the three small-stack
      tests of slopsh are left out by the same list of names (the owners' decision 329.b
      names the tests; the checks make the frames larger still), and the branch audit
      of `slopcrypto-test-ubsan-slopcc` reads slopcc's reviewed list (decision 330.b):
      the audit looks at the plain objects, so it is the same list on the same files.
      The UBSan objects' own jumps are audited in neither build. Alternatives: (a) as
      now; (b) let both fail until 14l.
- **Owners' decision: no `return` check (2026-12-19, question 331.a; it answers the
  first open question, option (a)):** "No check for a missing return value; the plan row
  is corrected." README §2's row for 14k and the roadmap no longer ask for the case
  program. Nothing changes in slopcc.
- **History: the open question that was answered (14k's acceptance row and `return`):**
  the row asked
  for a case program for "return from a value-returning function without a value"
  that traps with the instrumentation. C17 6.9.1p12 makes reaching the `}` of a
  value-returning function undefined only if the caller uses the value; the callee
  cannot know whether it will. GCC checks `-fsanitize=return` in C++ only (where
  reaching the `}` is itself undefined). slopcc does not implement it (choice 8).
  Options: (a) amend the acceptance row: no `return` check in C, as GCC (exact, the
  agent's recommendation); (b) a trap at the `}` of a value-returning function that
  is reached (fires on defined programs whose callers ignore the value: a false trap
  by C17, against the exactness 14k requires); (c) a trap at the call site
  when the value of a call that fell off the `}` is used (exact, but needs a way for
  the callee to tell the caller, e.g. a register or flag the calling convention does
  not have: an ABI change, against D-140's System V ABI).
- **Second open question (time budgets on the slopcc build), answered on 2026-12-20 by
  D-081 and D-191; no new decision:** D-081 says what a deadline is (4 times the slowest
  time measured on the slowest supported host, rounded up to 30 s for a whole run, at least
  60 s, and to 5 s for a step), D-191 that each build has its own. The managing agent
  applied it to D-149's question C and then to the UBSan programs here. Measured as D-149
  did, the host suites' steps in the D-070 test VM, the boots under TCG in the dev
  container, one run at a time (README §16 "The time limits" has every value):

  | Limit | GCC's builds, unchanged | Slowest | 4 x | slopcc's UBSan build |
  |---|---|---|---|---|
  | `SLOPCRYPTO_TEST_TIMEOUT`, a run | 120 s | 482.0 s | 1,927.9 | 1,950 s |
  | `SLOPUSER_TEST_STEP_LIMIT`, one hash and a 1 s wait for the lock | 15 s | 88.3 s | 353.1 | 355 s |
  | `PASSWD_TEST_STEP_LIMIT`, one hash | 15 s | 87.9 s | 351.7 | 355 s |
  | `PASSWD_TEST_STOP_LIMIT`, two hashes until the stop under the lock | 20 s | 172.6 s | 690.5 | 695 s |
  | `SLOPLOG_TEST_POLL_LIMIT`, a poll for a record | 10 s | 4.0 s (plain build; 2.3 s here) | 15.98 | 20 s |
  | `SLOPLOG_TEST_QUERY_LIMIT`, one `sloplog` | 5 s | 1.32 s (plain build; 0.76 s here) | 5.27 | 10 s |
  | `SLOPSH_TEST_RUN_LIMIT`, one run of the shell | 5 s | 6.36 s | 25.4 | 30 s |
  | `SLOPSH_FUZZ_TOTAL_LIMIT`, all inputs (a new variable) | 90 s | 69.5 s | 278.0 | 300 s |
  | `libc-test.sh` tag `slopcc-ubsan`, a run | 60 s | 23.5 s | 94.1 | 120 s |
  | `libc-test.sh` tag `slopcc-ubsan-debug`, a run | 870 s | 488.7 s | 1,954.7 | 1,980 s |
  | `slopcc-ubsan-libc`, one whole `libc-test.sh` | 900 s before | 1,292 s | 5,168 | 5,190 s |
  | `run-test-libc-ubsan-slopcc`, the boot | 60 s | 19 s | 76 | 90 s |
  | `run-test-slopinit-ubsan-slopcc`, the boot | 120 s | 36 s | 144 | 150 s |
  | `run-test-login-ubsan-slopcc`, the whole run | 660 s | 995.9 s | 3,983.6 | 3,990 s |
  | `run-test-stage6-system-ubsan-slopcc`, each boot | 270 s | 509.3 s | 2,037.3 | 2,040 s |
  | a password step of these two | 70 s | 93.2 s | 372.7 | 375 s |

  Every other limited step keeps its limit, `journal-fuzz`'s 90 s among them (2.3 s: the
  UBSan target runs no debug-allocator build). No limit of a GCC build, no test and no check
  changed, and nothing joined the left-out list. `make component-limits-test`, `make
  libc-test-limits` and `make run-test-images-test` pin the values of all builds.
  **Cost:** a hang is reported later: after up to 32.5 minutes in `slopcrypto-test`, 33 in a
  debug-allocator run of libc-test, 86.5 in a whole run of `slopcc-ubsan-libc`, 66.5 in the
  console login and 34 in a Stage 6 boot; CI's jobs end after 120. 14l's optimised build
  needs new measurements, and then shorter limits.
  *The agent's choices, awaiting the owners:* (i) `slopsh-fuzz`'s constant of 90 s became
  the default of a variable, as 14j did for the other suites; alternative: one longer limit
  for every build, which changes GCC's. (ii) Its value follows from the test VM, the host
  the rule's host suites are measured on; the dev container under Rosetta, where starting a
  process is slow, needed 211 s beside GCC's build: inside 300 s, and 4 times it would be
  870 s; alternative: 870 s. (iii) `slopcc-ubsan-libc` gives every build the tag whose limit
  is its own (GCC's reference runs had the tags of GCC's plain builds); alternative: keep
  the tags and raise the plain builds' limits, which changes GCC's. (iv) `sloplog-test` has
  the plain build's 20 s and 10 s, from that build's slower recorded runs; alternative:
  GCC's 10 s and 5 s, which fit the UBSan build's own times of 2026-12-20 (2.31 s and 0.76
  s).
- **History: the second open question as it was asked (raised by the review of part 2):**
  two fixed budgets may not hold for slopcc's unoptimised
  code. `slopsh-fuzz` runs 12,288 inputs in 90 s; under Rosetta both builds exceed it
  (2026-12-13, loaded host: GCC at input 4,612, slopcc at 2,619; the reviewer, idle:
  9,015 and 6,040), and with the budget raised both pass, slopcc about 1.5 times slower
  per input. `userdb-fuzz` gives each build 90 s; the slopcc plain `libc-test-debug`
  exceeds it (GCC's: 17 s), which choice 20 leaves out of the UBSan target. Whether
  an x86-64 host meets either budget with the slopcc build is unknown: CI run 49100100593 on `195c207e`
  passed `make check`, GCC's `slopsh-fuzz` among its targets, but the slopcc build's
  host suites ran in no CI job then (they do since 2026-12-20, below). Options if it does not: (a) raise
  the budget for the slopcc targets; (b) a smaller input count there; (c) leave the
  suites failing on the slopcc build until 14l (optimisation); (d) run them in a CI
  job of their own (D-149 choice 1). No budget was changed.
  *2026-12-20, measured again with 14j merged (README §16 "The time limits"):* three
  more suites meet the same kind of limit on the UBSan builds: `slopcrypto-test` (97.5 s
  alone, over its 120 s beside three other suites; GCC's UBSan build: 3.4 s), and one step
  each of `slopuser-test` and `passwd-test` (15 s for one password hash, which takes
  13.3 s alone and 16.6 to 18.0 s with four at once; GCC's: 0.6 s). `slopsh-fuzz` needed
  211 s and GCC's 162 s, side by side. These are D-149's open question C on slower
  programs, so one answer can serve both. No limit was changed that day.
  *2026-12-20, CI, natively (run 50561065416 on `e0b03289`):* of these only the step of
  `slopuser-test` exceeded its limit, on the plain and on the UBSan build (one password hash
  and a 1 s wait in 15 s). `slopcrypto-test` took 102 s (its whole suite; limit of the
  program 120 s), `slopsh-fuzz` 22 s of 90 s, `userdb-fuzz` 5 s, and `passwd-test` passed.
- **Review round (2026-12-13):** an independent review found a false trap (a floating
  value stored to a signed 1-bit bit-field: the bound -(2^k + 1) was built by setting
  a bit of the encoding, which for k = 0 was already set; now computed with sfval.c's
  exact arithmetic, and every float-to-integer bound of every width and format is a
  generated case), a missed trap (the bit-field width in initializers and compound
  literals), needless checks (a member of a declared array element, a floating value
  stored to a bit-field tested twice) and two differences from GCC, now choices 9 and
  10; each fix is test first (README §16 "The review round").
- **Why:** checks in the lowering cost one compare and one conditional jump each on
  the path where nothing is wrong, need two new instruction forms only (`ud2`, `jo`),
  and leave the uninstrumented output byte for byte unchanged; following GCC wherever
  C17 leaves a choice keeps slopcc's UBSan builds interchangeable with GCC's, which the
  case programs and the fuzzer compare directly.
- **Consequences:** every real source compiles with the checks (321 runs) and the
  instrumented assembly is larger than the plain one by the figures of README §16
  "Real sources and size"; libc-test's UBSan build compiled by slopcc behaves
  like GCC's. Since choices 12 to 20 the slopcc build also makes the UBSan builds of
  sloplibc and every C component; on 2026-12-13 their host suites gave the GCC
  build's results except slopsh's three small-stack tests and slopcrypto's branch
  audit (since 2026-12-20 left out by name, and checked with slopcc's list: choice 27), which fail exactly as on 14j's plain slopcc build, and no check trapped where
  GCC's did not; `slopsh-fuzz`, added in the review round, exceeded its 90 s budget on
  both builds under Rosetta. Of 14k's acceptance test the three small-stack tests are
  missing. CI run 49100100593 on `195c207e` passed libc-test's UBSan modes natively
  (`slopcc-ubsan-libc`) and the four UBSan QEMU suites under KVM far inside their deadlines
  (the largest share: 62.06 of 270 s). Since 2026-12-20 the host suites run in CI too, and
  the suites have time limits that follow from this build's own times (the second open
  question above).

## D-151 — slopcc's basic optimisation and its measured gain (Stage 8 #14l)

*The number was given by the managing agent: first D-148, renumbered D-151 on
2026-12-13 because PR #220 (slopfetch) had already taken D-148 (D-149 is 14j's, D-150
14k's).*

- **Date:** 2026-12-13 · **Status:** agent decision inside the owners' decisions of
  D-095 (§1 item 8: the fixed list, each with tests, plus a measured gain; item 26: the
  workload and how the gain is measured) and the managing agent's brief for 14l
  (2026-12-13: nothing added to the list, criterion 12.6 measured with a QEMU
  user-mode instruction-counting plugin, the compiler and assembler runs counted
  separately and added, `qemu-user` in CI and the dev container definition, structure
  copies inline, no `_Thread_local`, function sizes unchanged, `volatile` accesses never
  removed, merged or reordered, 14k's traps neither lost nor introduced). The numbered
  choices below are the agent's and await the owners.
- **Problem:** sub-item 14l must add constant folding and propagation, dead-code
  elimination and register allocation to slopcc, each with tests, and show that the
  stage-2 compiler built with them executes at least 2 times fewer instructions on the
  owners' workload, and has a `.text` at least 25% smaller, than built without.
- **Choice:** as README §18 describes: four passes on 14d's IR (`slopcc/opromote.c`,
  `ofold.c`, `odce.c`, `ra.c`, driven by `opt.c`) and an instruction selector for
  allocated vregs (`x86reg.c`); the plugin `scripts/qemu-insn-count.c` and
  `scripts/count-insns.sh` (build-time tools); the stage-2 builds through 14i's driver;
  `make slopcc-opt-gain`. The agent's choices:
  1. **Optimisation is off by default.** `-O1` (or `-O`) turns it on, `-O0` off, the
     last of them counts; every other level (`-O2`, `-O3`, `-Os`, `-Oz`, `-Ofast`,
     `-Og`, `-O01`, ...) is a usage error (status 2), read conservatively: slopcc has
     one level and does not pretend to have others. `--opt-passes=LIST` (`fold`,
     `dce`, `regalloc`, comma-separated) runs a subset of `-O1`, only together with
     `-O1`, so that each transformation can be shown and tested alone. Every build
     and suite that existed before 14l keeps its exact commands and output.
     Alternatives: (a) as now; (b) `-O1` by default (every build changes; the golden
     files would have to move); (c) `-O2`/`-O3`/`-Os` accepted as `-O1` (lets a GCC
     command line through unchanged, but claims levels slopcc does not have).
  2. **Promotion and copy coalescing count as register allocation.** The lowering of
     14d gives every C variable a frame slot read and written by loads and stores, so
     an allocator alone would only see temporaries. `opt_promote` turns a scalar
     automatic object (a whole 1, 2, 4 or 8-byte integer, pointer, float or double;
     never volatile, never address-taken, never a block operand) into a vreg, and
     `opt_coalesce` removes copies. Constant propagation through variables needs the
     promotion too. Alternatives: (a) as now; (b) promotion counted as part of
     constant propagation; (c) no promotion (the gain would not be reached).
  3. **Only integer vregs get registers.** `float`, `double`, `long double` and
     `__int128` values keep their frame homes and x86.c's code; so do the operand of an
     integer-to-floating conversion and the result of a floating-to-integer one, which
     x86.c reads and writes in memory. A function with an `__asm__` statement gets
     neither promotion nor allocation (its operands name frame slots and registers the
     allocator would have to model). Alternatives: (a) as now; (b) SSE registers for
     `float` and `double` (more instruction forms, more risk, not needed for the
     gain); (c) asm functions allocated around the statement.
  4. **The pool.** `%r8`, `%r9`, `%r10` (caller-saved: only for a vreg that is not
     live across a call, and `%r8`/`%r9` neither for a vreg defined before the last
     parameter is read nor for one a call reads) and `%rbx`, `%r12`–`%r15`
     (callee-saved: saved with `movq` into the frame in the prologue and restored
     before each return, only when used). `%rax`, `%rcx`, `%rdx`, `%rsi`, `%rdi` and
     `%r11` stay the scratch registers of x86.c's sequences. Linear scan over
     intervals without holes, spilling the interval that ends last. Alternatives: (a)
     as now; (b) the argument registers in the pool too (needs moves around every
     call); (c) `push`/`pop` for the saves (changes the frame layout of 14d).
  5. **A liveness cap.** Liveness takes four bit sets per block; when they would pass
     32 MiB a function keeps every vreg in its home, which is correct and
     unoptimised. The cap bounds memory only; time is choice 20.
  6. **What dead-code elimination removes.** Unreachable blocks, and instructions
     whose result nobody reads when removing them changes nothing but time: integer
     arithmetic, comparisons and conversions, copies, constants, addresses and
     non-volatile loads. Kept: stores, calls, `__asm__`, volatile loads, every
     operation marked trapv (14k), a division or remainder whose divisor is not a
     known constant other than 0 (and -1 when signed), and floating arithmetic and
     conversions, which can raise exception flags. A removed load could have faulted;
     C17 makes such a program undefined, and 14k's null and alignment checks are
     branches, which are never removed. Alternatives: (a) as now; (b) keep every load.
  7. **Floating folds are exact only (D-143's arithmetic).** Folded: negation of any
     value (a sign flip, NaNs and subnormals included, as the processor does it), a
     widening conversion of a value that is not a NaN or subnormal, an integer
     converted to a floating type that holds it exactly, and comparisons of values
     that are zero, normal or infinite. Never folded: `+ - * /`, conversions to
     integers, narrowing conversions, anything on a NaN or subnormal operand of a
     conversion or comparison (they raise flags). Alternatives: (a) as now; (b) fold
     whatever rounds to the same value (loses the inexact flag).
  8. **An uninitialised variable reads what its register holds.** C17 makes the value
     indeterminate. Without optimisation it was the old content of the frame slot;
     with `-O1` it is whatever the register or home holds, and folding treats a use
     before the only definition, a constant, as that constant.
  9. **The gain's stage 2.** `make slopcc-stage2` builds two trees, `build/slop-stage2-O0`
     and `-O1`: slopcc's and slopas's own sources compiled by the GCC-built slopcc (stage
     1) with `-O0` or `-O1`, assembled by the GCC-built slopas, linked by slopld against
     a `libsloplibc.a` compiled the same way. The workload runs both stage-2 compilers
     without an `-O` option (the default, as the build compiles sloplibc) on the 59 C
     sources of `libsloplibc.a`, and the stage-2 slopas of the same tree on each
     output; every run is counted and the counts added. Alternatives: (a) as now; (b)
     GCC's sloplibc in the stage-2 programs; (c) the workload with `-O1`; (d) the
     GCC-built slopas for the assembler runs.
  10. **"Built with slopcc alone" for stage 2** is 14i's driver (`scripts/slopcc-build.py`)
      with one change: the `-S` form may take one `-O0` or `-O1`, directly after `-S`
      and the UBSAN words (`slopcc -S [UBSAN_FLAGS] [-O0|-O1] OPTION... -o FILE.s
      SOURCE.c`), where `scripts/slopcc-libc.mk` puts `SLOPB_OPT`. Any other level, a
      second `-O`, an `-O` among the other options or before the UBSAN words, and an
      `-O` in the `-E -P` form fail the check (cases `opt-other`, `opt-repeated`,
      `opt-misplaced`, `opt-before-ubsan`, `opt-preprocess`). Until the review of PR
      #221 the check took `-O0`/`-O1` as ordinary options, anywhere and any number of
      times. Alternatives: (a) as now, one fixed place; (b) anywhere, any number (the
      first version: looser than 14i's fixed forms).
  11. **`SLOPB_OPT=-O1`** builds 14i's and 14j's slopcc build with `-O1` in its own
      trees (`build/slop-O1`, `build/slop-O1-run`, its own audit stamps and image
      names), so that every component suite can run on optimised code. It is not part
      of `make check` (since 2026-12-20 CI runs slopsh's suites on it, choice 28); empty, the default, keeps 14i's and 14j's commands exactly.
      Alternatives: (a) as now; (b) the slopcc build optimised by default; (c) both
      builds in `make check` (doubles the slopcc build's time).
  12. **`imul` never takes an immediate.** The two-operand `imul` has no immediate form;
      the constant goes into `%rcx`. The three-operand form would be one more new form.
  13. **`make check` gains** `slopcc-opt-test`, `slopcc-codegen-fuzz-opt` (10,000
      programs), `slopcc-opt-suites` (eleven slopcc suites again with `SLOPCC_OPT=-O1`),
      `qemu-insn-count-test` and `slopcc-opt-gain`, which fails below either threshold.
      Golden files stay `-O0`. Alternatives: (a) as now; (b) the `-O1` suites and the
      gain in a CI job of their own. Measured cost: on CI (`6857a2b1`, 2026-12-13) the
      `make check` job took 83 minutes (11:28:18 to 12:51:49 UTC; the root job 62),
      against 43 minutes on 14i and 14j and 62 on 14k. Which of 14l's targets belong in
      `make check` is a point for the owners; none was moved.
  14. **The dev container definition** is not in this branch (only
      `experiments/rust-rewrite` has one), so `qemu-user` went into CI's package list
      only; where the definition should live is the owners' question.
  15. **The instruction selector of `-O1` (`x86reg.c`).** Once vregs have registers,
      x86.c's scheme (every operand loaded into a scratch register from its home, the
      result stored back) is replaced, for integer instructions, by one that uses an
      operand where it is: a register, an immediate for a constant that fits (32-bit
      sign-extended; 8-bit for shift counts), or a memory operand for a vreg in its
      home (`addl -80(%rbp), %r9d`, `cmpl $65535, -600(%rbp)`, `idivq -24(%rbp)`),
      also for vregs that stay in their homes. A comparison with 0 is `test r,r`, a
      zero is `xor r,r`, and a vreg with a single `IR_CONST` definition (`RL_CONST`)
      gets no storage at all: each use takes the immediate. It writes 39 instruction
      forms that `-O0` never writes (README §18), which slopas accepts and assembles
      like GNU as. Part of this is needed to use registers at all; the memory and
      immediate operands for vregs in their homes are an improvement of instruction
      selection beside allocation, and they are inside the measured gain. How much of
      the gain they give is **not measured**: without `regalloc` the code is x86.c's
      (`--opt-passes=fold,dce` gives the `-O0` selector), so `--opt-passes` cannot
      separate the selector from allocation, and the stage-2 builds go through the
      build check, which takes only `-O0` or `-O1` (choice 10); measuring it would need
      new code. Alternatives: (a) as now; (b) a minimal selector that only reads and
      writes allocated registers and loads every other operand into a scratch register
      as x86.c does (fewer new forms, a smaller gain).
  16. **Frame compaction at `-O1`.** After allocation the frame has homes only for the
      vregs that need one (`nhomes`, plus the scratch home), promoted objects get no
      slot, and the callee-saved registers' save slots are below the homes. Without
      allocation every vreg has a home, as in 14d. Frame sizes change no instruction
      count by themselves; they are why `sh_p_compound` goes from 1,208 to 56 bytes.
      Alternatives: (a) as now; (b) 14d's layout kept at `-O1` (every vreg and object a
      slot, registers on top).
  17. **Copy propagation inside coalescing.** `opt_coalesce` first propagates copies
      within each block (a use of a copy's destination reads the copy's source
      directly while neither has been written since the copy), then computes a value
      that only a copy reads straight into the copy's destination. The first step is
      propagation, counted under choice 2 with register allocation rather than under
      "folding and propagation". Alternatives: (a) as now; (b) counted as
      propagation; (c) no copy removal (more moves, more registers in use).
  18. **A second round after a folded branch.** When folding turns a conditional branch
      into a jump (the control flow changes), folding and dead-code elimination run
      once more before allocation (with both `fold` and `dce` selected): blocks became
      unreachable, and a vreg assigned in two blocks (a value of `&&` or `?:`) can be
      left with one definition that folding then propagates. Alternatives: (a) as now, one extra round; (b) one round only;
      (c) repeat until nothing changes.
  19. **Dead-code elimination also removes** unused `IR_PARAM` reads (the argument
      stays in its register or stack slot, nothing else reads it) and unused `pair`,
      `hi`, `umulw`, `clz`, `ctz` and `bswap` (integer operations that cannot trap;
      choice 6 calls them conversions and arithmetic). `clz` and `ctz` of 0 are never
      folded (README §18), but an unused one is removed: its result is undefined, the
      instruction raises nothing. Alternatives: (a) as now; (b) keep them.
  20. **No time bound on liveness.** The data flow visits the blocks in postorder from
      the entry, so a pass carries liveness along any chain of jumps whatever their
      layout order, and the number of passes is bounded by the loop nesting, not by
      the number of blocks; each pass is linear in blocks × tracked vregs / 64. Until
      the review of PR #221 the passes ran in reverse layout order, and a chain of
      jumps backwards in the layout took one pass per block: a 9,000-label reverse
      `goto` chain with 6,000 variables compiled in 15.2 s at `-O1` against 0.19 s at
      `-O0` (Rosetta 2, dev container); now 0.84 s, the same output.
      `qemu-insn-count-test` bounds the work: on 2,000 such blocks with 1,500 live
      variables `-O1` must execute fewer than 4 times `-O0`'s instructions (now 2.45
      times; 19 times before). There is no pass cap or time limit: a function with
      deep loop nesting and many live variables can still take long. Alternatives:
      (a) as now; (b) a cap on passes or on blocks × tracked vregs that falls back to
      homes (bounded time, an unoptimised function past it).
  21. **`-O` with options that write no code.** With `-E`, `-fsyntax-only`, and the
      token, tree and type dumps, `-O0`/`-O1`/`-O` are accepted and ignored (as GCC
      does); another level is still a usage error. Alternatives: (a) as now; (b) a
      usage error with options that do not optimise.
  22. **The counting rules.** Each counted run gets a fixed environment (`env -i`, plus
      the shell's `PWD`, `SHLVL` and `_`) and a fresh output path (slopcc runs 74
      instructions more when its output file exists); a `rep` string instruction counts
      as one, however many times it repeats (QEMU executes it as one guest
      instruction); a program that forks gives one count per process and is refused;
      the plugin is written against plugin API version 7 (QEMU 11.1.4 in the dev
      container; CI installs Arch's current `qemu-user`, a rolling release). The exact
      counts can change with the QEMU version; the gain check enforces the thresholds,
      not the counts. Alternatives: (a) as now; (b) `rep` iterations counted (needs
      a per-iteration callback); (c) a pinned QEMU version in CI.
  23. **The gain check also compares outputs.** Before the counts are used, every
      assembly file and object must be identical from both stage-2 builds and from the
      GCC-built tools, so an optimisation that changed the generated code would fail
      the gain check, not only the other suites. Alternatives: (a) as now; (b) the
      thresholds only.
  24. **The stage-2 builds' source directories.** Since 14i's review the driver hashes
      and copies only the directories named by `--source-dirs` and replays the build
      from that copy (D-145). Each driver run names its own set, so the two stage-2
      trees get `SLOPCC2_SOURCE_DIRS` (`slopcc sloplibc slopinit sloplog scripts`) and
      the slopcc build, also with `SLOPB_OPT=-O1`, keeps 14j's `SLOPB_SOURCE_DIRS`. The
      set is derived from the recorded commands by 14j's rule: the top directory of
      every source (`slopcc`, `sloplibc`) and of every `-I` option (`sloplibc`,
      `slopinit`, `sloplog`), and `scripts` for the makefile. The replay shows the set
      is enough: without `sloplibc` it fails (127 problems). `slopinit` and `sloplog`
      are named by the `-I` options, but no stage-2 source reads a header there (the
      replay passes without either); they are kept, as 14j's rule asks. Alternatives:
      (a) as now; (b) only the directories the replay needs (`slopcc sloplibc
      scripts`).

  *Added 2026-12-20, with 14k's thread features (D-200) merged; choice 28 is the owners',
  25 to 27, 29 and 30 are the agent's and await them:*

  25. **`-O1` leaves every access with a memory order alone.** README §14 "Atomic
      builtins" forbids removing, duplicating, splitting, widening and merging one; the
      passes keep to the plainest reading: an unused load with an order stays, `relaxed`
      too; an object with one such access stays in memory, also a local whose address
      nobody takes; a `seq_cst` store is always the `xchg` of the unoptimised code; and no
      pass moves any instruction, so no order has to be reasoned about. Before this the
      optimiser got all of it wrong but the moves (README §18). Alternatives: (a) as now;
      (b) remove an unused `relaxed` load that is not `volatile`, and promote an `_Atomic`
      local that cannot be shared (both allowed by C17, for code no source has).
  26. **The address of a thread-local object is an ordinary value once computed.** It is
      computed where the source takes it, from `%fs:0`, and may stay in a register until
      the function returns, also across calls. This relies on one call of a function
      running on one thread throughout, which the kernel's threads give. It is never a
      constant to the folder, and reads of `__builtin_thread_pointer` are never removed or
      joined. Alternatives: (a) as now; (b) compute the address again after every call
      (needed only with a user-level scheduler that moves running functions between
      threads).
  27. **What `-O1` may not touch is compared, not only sampled**
      (`tests/slopcc/optkeep.py`): the IR dump and the assembly with and without `-O1`
      must hold the same atomic and volatile accesses, stores, calls, block operations,
      traps and thread-pointer reads, in order, in every block that is left. It runs on
      the case programs, on every C source and on the fuzzer's units. An optimisation that
      is allowed to change one of these later must change this check too. Alternatives:
      (a) as now; (b) single cases only.
  28. **slopsh's tests run on the `-O1` build (the owners' decision of 2026-12-19,
      question 329.b: "For the slopcc build, the slopsh tests are run on the `-O1` build
      (no change to the compiler).")** `slopcc-slopsh-opt-test` runs both slopsh suites,
      plain and UBSan, on `build/slop-O1` with no test left out.
  29. **Where and beside what they run.** In 14j's CI job, as the last step of
      `slopcc-components-test`, after the build of `build/slop-O1` (`slopcc-libc-opt`),
      which runs beside the other suites. The unoptimised build keeps its two slopsh runs
      without the three small-stack tests, because it is the build the components' other
      suites and the QEMU suites use. slopcrypto's branch audit is not run on the `-O1`
      build: it was not before, and it would need a list reviewed from the `-O1` code.
      Alternatives: (a) as now; (b) only the `-O1` runs (shorter; the unoptimised slopsh
      then runs in QEMU only); (c) every component suite on the `-O1` build too.
  30. **The `-O1` build keeps the time limits of the unoptimised slopcc build.** Its suites
      run through the same targets, whose limits follow D-081's rule for slower code, so
      they hold a fortiori. The limits that only `-O1` runs meet, and the defaults where
      such a run uses them, were checked on the D-070 host and hold 4 times over for every
      step of slopcc, the assembler and the programs (README §18 "The time limits of the
      `-O1` runs", with four that do not for GCC's compiles); none was changed. The cost is
      that a hang on the `-O1` build is reported as late as on the unoptimised one.
      Alternatives: (a) as now; (b)
      limits of its own for the `-O1` build by the same rule, shorter (a password hash, for
      example, takes a fifth of the time), which needs a new set of slow-host measurements
      and a third column in `component-limits-test`.
- **Why:** the most conservative reading of every point the owners left open: one
  level, off by default; only what the measurements need (integers in registers, the
  three listed transformations); every transformation exact (no folding that could
  change a result, a trap or an exception flag); the existing builds, golden files and
  suites unchanged; the gain measured on exactly the owners' workload and checked by
  `make check`.
- **Consequences:** the stage-2 slopcc built with `-O1` executes 2.990 times fewer
  instructions on the workload than built with `-O0` and its `.text` is 63.9% smaller
  (README §18, 2026-12-20; 2.973 and 64.1% on 2026-12-13); both thresholds are met. `make check` takes longer (the `-O1` suites,
  the 10,000-program fuzz, two stage-2 builds and 236 counted runs under
  `qemu-x86_64`). CI needs `qemu-user`.

## D-152 — slopcc self-hosting: stage 2 equals stage 3 (Stage 8 #14m)

- **Date:** 2026-12-13 · **Status:** agent decision inside the owners' plan row 14m
  (README §2: "stage 1 = slopcc built by GCC; stage 2 = built by stage 1; stage 3 = built
  by stage 2; stage 2 and stage 3 (and the `libsloplibc.a` each links) are
  byte-identical and stage 2 passes every slopcc test") and ROADMAP criterion 12.5, and
  the managing agent's brief for 14m (2026-12-13: build exactly the row, reuse 14i's
  driver and 14l's stage-2 build, no design decisions, the most conservative reading of
  every open point recorded here). The numbered choices below are the agent's and await
  the owners, except where choice 7 names a decision of the owners.
- **Problem:** show that slopcc compiles itself to a fixed point: the compiler GCC built
  (stage 1) builds a compiler (stage 2), which builds a compiler (stage 3) identical to
  itself, each stage linked against a C library the stage before it compiled, and that
  stage 2 is as good a compiler as stage 1 by the project's own tests.
- **Choice:** as README §19 describes: 14l's stage-2 trees (`build/slop-stage2-O0` and
  `-O1`, `scripts/slopcc-stage2.mk` through `scripts/slopcc-build.py`) hold the whole
  toolchain; stage 3 (`build/slop-stage3-O0`, `-O1`) is the same makefile and driver
  with stage 2's four tools; `make slopcc-selfhost` audits the 16 tool binaries and runs
  the new `slopcc-build.py compare`; `slopcc-selfhost-compare-test` plants differences
  in copies; `slopcc-libc-stage2` remakes 14i–14k's build with stage 2's tools and
  requires it to equal stage 1's; `slopcc-stage2-suites` and `slopcc-stage2-opt-suites` run
  30 slopcc suites with stage 2's tools (`SLOPCC_TOOLS`). The agent's choices:
  1. **Each stage is the whole toolchain.** slopcc, slopas, slopld and sloparc, with the
     `start.o` and `libsloplibc.a` they are linked against, all compiled, assembled,
     archived and linked by the stage before (the row's "(and the `libsloplibc.a` each
     links)", and the purpose of 14n: building on Slopinux with no GCC). Stage 1 is the
     GCC build of the four tools as it is (`build/bin`, GCC `-O2` with the project's
     flags, GNU as and ld). Alternatives: (a) as now; (b) only slopcc, assembled and
     linked by stage 1's (or GNU) tools; (c) also the debug allocator's library and the
     UBSan builds and fuzzers of the tools (D-150 builds none of the toolchain with
     slopcc; not needed by the row).
  2. **Stage 2 is 14l's stage-2 tree, extended.** `scripts/slopcc-stage2.mk` builds
     slopld and sloparc too (436 commands, 293 files per tree instead of 390 and 261);
     stage 3 is the same file through the same driver, the tools chosen only by
     `--tool`, stage 2 verified first. So both stages run exactly the same commands, and
     the driver's fixed forms, record and replay (D-145) prove for each stage which four
     programs made every file and that nothing else did. Stage 3 reads the same source
     directories as stage 2 (`slopcc sloplibc slopinit sloplog scripts`, D-151 choice
     24; slopld's and sloparc's sources are in `slopcc/`), shown by its replay from a
     copy of them; the only files it takes from stage 2 are the four tools, which the
     driver hashes as tools, and its `start.o` and `libsloplibc.a` are outputs of its
     own build. Alternatives: (a) as now; (b) a makefile of its own for 14m (two
     descriptions of one build that could drift).
  3. **Both optimisation levels.** The default (`-O0`) is the self-hosting chain the
     row asks for; `-O1` is the same mechanism (the trees exist for 14l's gain) and
     costs one more stage-3 build: stage 2 `-O1` compiled by stage 1 with `-O1`, stage 3
     `-O1` compiled by stage 2 `-O1` with `-O1`. Alternatives: (a) as now; (b) `-O0`
     only; (c) also mixed chains (stage 3 at `-O1` from the `-O0` stage 2).
  4. **What "byte-identical" compares.** Every file the driver checked in both trees:
     the four tool binaries, `libsloplibc.a`, every object (`start.o` among them), every
     assembly file and the four link maps; the maps after each tree's own path is read
     as `DIR` (a map names its inputs by absolute path), every other file unchanged;
     and the two records, which must hold the same commands in the same order (paths
     read the same way). Alternatives: (a) as now; (b) only the binaries and the
     archive; (c) maps left out.
  5. **How "stage 3 used only stage 2's tools" is shown.** The driver's own checks for
     the stage-3 build (empty environment, `PATH` of `mkdir` and four links, every
     command one of the six fixed forms, the replay with the hashed tools reproducing
     every file) plus `compare --b-tools`: each of stage 3's `toolbin` links leads to
     stage 2's `bin/` file of the same name; stage 2's lead to `build/bin`. No GCC,
     GNU as, ld or ar runs after stage 1 (the record holds no other program).
  6. **"Stage 2 passes every slopcc test".** Read as: every slopcc target of
     `make check` that runs slopcc, slopas, slopld or sloparc runs with stage 2's
     (`-O0`) instead of stage 1's, unchanged otherwise (30 suites, then the eleven
     `-O1` suites of `slopcc-opt-suites`, through one variable `SLOPCC_TOOLS` the
     suites' scripts read); their UBSan builds (`slopcc-ubsan`, `slopas-ubsan`, ...)
     stay the GCC-built ones, which stage 2 has none of, so every "slopcc-ubsan gives
     the same output" check now compares stage 2 with stage 1's UBSan build; and the
     slopcc build of 14i–14k (`slopcc-libc`, whose tree `slopcc-libc-test`,
     `slopcc-libc-compare`, `slopcc-libc-repro` and the QEMU boots use) is made again
     by stage 2's tools and must equal stage 1's byte for byte, so those suites would
     have run on stage 2's output. Not run with stage 2: `slopcc-parse-fuzz`,
     `slopcc-sema-fuzz` and `slopld-fuzz` (in-process fuzzers of the GCC-compiled code,
     which run none of the four programs) and `slopcc-opt-gain` (it measures the stage-2
     trees themselves; stage 1's slopcc and slopas only make the output and the size it
     compares them with). Alternatives: (a) as now; (b) only stage 2 = stage 3 (the row's
     second half left to the existing suites on stage 1); (c) the stage-2 runs replacing
     the stage-1 runs (stage 1 would then be untested).
  7. **Where the targets run.** **Decision** (relayed by the project member who forwards
     the owners' decisions, 2026-12-19): 14m's self-built (stage-2) suites get their own
     CI job, like 14j's `make slopcc-components-test` job (D-149 choice 1). CI could not
     finish `make check` with them within its 2-hour limit (run 50022955417, 2026-12-17:
     both jobs cancelled, 17 of the 30 suites done), because they ran one after the
     other at its end. So CI jobs of their own run them (choice 12), and `make
     check` keeps `slopcc-stage3`, `slopcc-selfhost`, `slopcc-selfhost-compare-test`,
     `slopcc-stage-ir` and `slopcc-libc-stage2`. The details are choice 12. (Until
     2026-12-20 all five targets were in `make check`.)
  8. **How the suites and the slopcc build are pointed at stage 2.** One variable each,
     whose default keeps every command as it was: `SLOPCC_TOOLS` (a directory holding
     `slopcc`, `slopas`, `slopld` and `sloparc`; read by the 28 suite scripts that run
     them and by the `slopcc-fuzz` and `slopas-fuzz` recipes; default `build/bin`) and
     `SLOPB_TOOLS` (the tools the driver gives 14i's build of `build/slop`; default
     `build/bin`). Alternatives: (a) as now; (b) overriding `BIN` (it would also move
     the GCC-built UBSan tools, the fuzzers and every other program of `make check`);
     (c) copies of the suites for stage 2 (two descriptions of every suite).
  9. **`slopcc-libc-stage2`.** The `-O0` build of 14i–14k (`build/slop`: sloplibc,
     libc-test, every component, the C test programs and their UBSan builds; 1,585
     commands, 1,092 files) is made again by stage 2's four tools in
     `build/slop-by-stage2` and compared with stage 1's by the same `compare` (every
     file and the record, `--b-tools` the stage-2 directory). If the two are equal,
     every suite and QEMU boot of 14i–14k has run on stage 2's output, without being run
     twice. Alternatives: (a) as now; (b) the component suites run again on the
     stage-2 build (the same files if the comparison passes, and not needed if it
     does not); (c) also the `SLOPB_OPT=-O1` build (not in `make check`, D-151
     choice 11).
  10. **Names.** Stage 3's trees `build/slop-stage3-O0` and `-O1` beside 14l's
      `build/slop-stage2-*` (driver names `slopcc-stage3-O0`/`-O1`); the stage-2 build
      of 14i–14k `build/slop-by-stage2`; targets `slopcc-stage3`, `slopcc-selfhost`,
      `slopcc-selfhost-compare-test`, `slopcc-libc-stage2`, `slopcc-stage2-suites` and,
      since 2026-12-20, `slopcc-stage2-opt-suites` and `slopcc-limits-test`.
  11. **The bug 14m found is not fixed here, and the targets that show it stay in
      `make check`.** slopcc's output depends on the compiler that built slopcc (README
      §19 "Bug found"): stage 1 and stage 2 give different (equally correct) assembly
      for UBSan alignment checks, `__int128` operations and the overflow builtins.
      Stage 2 = stage 3 holds; `slopcc-libc-stage2` and every stage-2 suite check that
      compares stage 2's text with stage 1's (`slopcc-ubsan` "gives the same
      assembly", golden IR dumps) fail. The brief excludes fixes outside 14m, and a
      failing test is not weakened (AGENTS.md §5), so `make check` stops at
      `slopcc-libc-stage2` until the bug is fixed. Alternatives: (a) as now; (b) the two
      targets outside `make check` until the fix; (c) the fix made in 14m (the
      arguments sequenced into locals at the 29 sites; outside the brief).
      **Follow-up (2026-12-17, owner request #227):** implement (c) as a
      separate fix. Emit right-hand operands first to preserve existing GCC
      dumps and vreg numbering. Compare raw stage-1 and stage-2 IR as well
      as the existing full-tree comparisons; do not normalize instructions.
  12. **The CI jobs of the stage-2 suites** (2026-12-20; details the decision of choice 7
      leaves open; the agent's choice, awaiting the owners). There are two: one job took
      1 h 42 min of its 2 hours on a slow runner and 59 minutes on a fast one (runs
      50571674080 and 50576567369). `slopcc-stage2-suites` has `slopcc-selfhost`, the runs
      without tools and 29 plain suites; `slopcc-stage2-opt-suites` has the eleven at
      `-O1` and the plain `slopcc-codegen-fuzz`, so that the two take about as long (49
      and 58 minutes on the slow runner, estimated; README §19 "Time"). Each has the limit, the
      user and the options of 14j's (2 hours, the ordinary user, `make -j$(nproc) -k
      -Otarget`). Nothing stops being tested: the 30 suites and the eleven at `-O1` are
      the ones `make check` ran, with the same inputs. Each is a target of its own,
      `stage2-NAME` or `stage2-opt-NAME`, which runs side by side with the others and
      prints a `suite-time:` line. The stage-1 runs are no longer prerequisites, because
      `make check` runs them in its own job; if both are named as goals of one make, the
      stage-1 runs come first, as before. `slopcc-selfhost` runs in `make check` and in
      the first stage-2 job, so the stage 2 under test is known to equal stage 3. `make
      slopcc-stage2-suites-check`, in `make check`, fails if a compiler suite of `make
      check` is neither in one of the jobs nor listed with a reason for leaving it out, or
      if a run is in both, and shows it by taking each run out of a copy of its job;
      `stage2-no-tools-NAME`, in the first job, requires each suite to fail without the
      tools. Alternatives: (a) as now; (b) the jobs
      also run the in-process fuzzers and `slopcc-opt-gain` (they would repeat `make
      check`); (c) two jobs, the plain and the `-O1` suites exactly apart (the first would
      take about 70 minutes on the slow runner); (d) the jobs run also as root, as `make
      check` is (not built; an open question); (e) one job, as until 2026-12-20, with more
      suites side by side (the suites already keep every CPU busy). In their first run
      (50599417993, 2026-12-20) the two took 23 and 32 minutes.
  13. **Time limits per build of the tools** (2026-12-20; D-081's and D-191's rule
      applied; the agent's choice, awaiting the owners). Two limits stopped correct suites
      in run 50571674080: 120 s for one `slopas` command and 900 s for one run of
      `libc-test.sh` in `slopcc-ubsan-libc`. `tests/slopcc/limits.py` holds the limits that
      depend on the build: the values of before with the GCC-built tools, and 4 times the
      slowest time measured in the D-070 test VM, rounded up to 30 s, with
      `SLOPCC_LIMITS=stage2`, which only the stage-2 recipes set. `slopas-test` 120 -> 1,410
      s; `slopcc-ubsan-libc` 900 -> 5,190 s, and 1,710 s for each program of its script; and
      nine more limits that kept less than a factor of 4 (README §19 "Time
      limits on stage 2" has each measurement). `slopcc-limits-test` pins both columns.
      **Cost:** a hang in `slopcc-ubsan-libc` is reported after up to 86.5 minutes instead
      of 15, one in `slopas-test` after 23.5 instead of 2. **Open:** GCC's
      compiles and the programs that `slopcc-ubsan-libc` and `slopld-diff` run do not
      depend on the stage, so `make check`'s unchanged limits for them break the rule too
      (1,292 s against 900 s, 381 s against 300 s).
      **2026-12-20, after 14k's new limits (D-150):** `slopcc-ubsan-libc` is no longer in
      the table. Both builds of the tools have 14k's limits: the same 5,190 s for the
      script, 900 s for any other command and, for each program, the limit of its build tag
      (at most 1,980 s, above the 1,710 s chosen here). Ten limits depend on the build. Open
      remain GCC's compiles in `slopcc-codegen-fuzz`, `slopcc-abi-matrix`, `slopcc-run-test`
      and `slopcc-ubsan-test` and the programs of `slopld-diff`.
      Alternatives: (a) as now; (b) the new values for both builds (the brief keeps the
      GCC-built tools' limits); (c) only the two limits that failed on CI.
- **Why:** the most conservative reading of every open point: the whole toolchain in
  every stage; every file compared, not a chosen few; the proof of who made each file
  from the build's own record, not from flags; every suite that can run on stage 2 runs
  on it; nothing added that the row does not need; a bug found is reported, not worked
  around.
- **Consequences:** stage 2 and stage 3 are byte-identical at `-O0` and at `-O1` (293
  files and 436 recorded commands each; README §19), and the 16 tool binaries pass the
  ELF audit. (2026-12-20, with the thread features and
  `slopcc -c`: 317 files and 472 commands.) When 14m was first built (2026-12-13) the
  second half of the row was not met: the bug of choice 11 made `slopcc-libc-stage2` (369
  files of 1,092 differed) and 9 of the 30 stage-2 suites and 5 of the 11 at `-O1` fail.
  Since the fix of 2026-12-17 `slopcc-libc-stage2` passes (2026-12-20: 1,270 files and
  1,848 commands the same); that the suites pass is for the CI job of choice 7 to show.
  The other failures of the local runs are qemu-user artefacts, the same
  in stage 1's or GCC's builds there (README §19 has every suite, its result, cause and
  time). `make check` gains, measured in the dev
  container under Rosetta: the stage-3 builds and comparisons about 1 to 2 minutes, the
  compare test 14 s and `slopcc-libc-stage2` about 5 minutes. The stage-2 suites (about
  1 h 45 min there one after the other, estimated; README §19 "Time") are in the CI job
  of choice 7. No test or input count was changed for time; the time limits on stage 2 are
  choice 13.

---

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
- **Semantic analysis (14c):** the rules are in README §9. An atomic type keeps its
  qualifier bit on the lvalue's type and differs from the plain type in every
  compatibility check; a read or `=` needs no new node. The `__atomic_*` builtins are
  type-generic in their first argument; `_Thread_local` needed only tests.
- **The agent's choices in semantic analysis, awaiting the owners** (the same reading):
  - `_Atomic` only on integer and enum types of at most 8 bytes, as objects, members,
    array elements, pointees or compound literals, read, assigned with `=`, initialized
    and addressed, and in casts (no source uses the casts and compound literals; the
    alternative is to refuse them); refused as not supported yet: other types,
    parameters and return types, members of packed structs, `++`, `--`, compound
    assignment, asm operands and `va_arg`. The alternative is the whole of C17's
    `_Atomic`, which needs locked read-modify-write code and, for larger types, a lock
    or `cmpxchg16b`;
  - an `_Atomic` bit-field is an error: C17 6.7.2.1p5 makes it implementation-defined
    whether one is permitted, and GCC permits none. The alternative is to accept it;
  - a string literal initializes no array of atomic characters, also inside another
    array or a struct (6.7.9p14 is about arrays of character type). The alternative is
    GCC 16.2.1's: it refuses `_Atomic char s[4] = "abc";` but accepts `_Atomic char
    s[2][4] = { "abc", "def" };` and the same in a struct member;
  - the object of an `__atomic_*` builtin is unqualified and an integer of at most 8
    bytes other than `_Bool` and enum, or a pointer (not for add and sub). The
    alternative is what GCC takes: also `volatile`, `_Atomic`, enum and `__int128`
    objects, `_Bool` ones except for add and sub, `const` ones for a load, and pointers
    for add and sub.
    *Amended 2026-12-19:* the object may be `volatile`, because
    `tests/rust/optional-init.c`, which came with `main`, loads and stores a `volatile
    int`, and the tools gain what the sources use (second decision above). GCC's
    documentation of the builtins does not mention qualifiers, so GCC 16.2.1's verdicts
    with `-std=c17 -pedantic-errors` settled each case. Values and results have the
    unqualified type, as GCC's have. Beyond `volatile`, the agent's choice, awaiting the
    owners:
    - a load also takes a `const` or `const volatile` object, as GCC does: it writes
      nothing and its value has the plain type. No source uses it; the alternative is to
      keep refusing it;
    - an `_Atomic` object, also as the expected value, stays refused although GCC takes
      it: an atomic type is no qualified version of the plain one and may differ from it
      in size and representation (6.2.5p27), and GCC does not document the mix. The
      alternative is to accept it;
    - refused by GCC and slopcc alike: a `const` object where the builtin writes, a
      `restrict` pointer object, and an expected pointer whose pointee is `const`,
      `volatile` or `restrict`, also when the object is `volatile`;
  - memory orders must be constants valid for the operation, the failure order not
    stronger than the success order, as GCC's documentation says, although GCC 16.2.1
    accepts others with at most a warning; `__ATOMIC_SEQ_CST`, `__ATOMIC_CONSUME` (where
    that documentation allows it: not for a store) and a weak compare-exchange are
    refused as not supported yet. The alternative is to accept every documented order,
    also one known only at run time;
  - values given to the builtins convert as if by assignment, with its constraints; the
    alternative is GCC's silent conversion between pointer types, also dropping
    qualifiers, and between pointers and integers (`int i, *p; __atomic_store_n(&i, p,
    3);`), which 6.5.16.1p1 does not allow without a cast;
  - `__STDC_NO_ATOMICS__` stays defined, because there is no `<stdatomic.h>` and the
    support is partial; the alternative is to leave it undefined.
- **Why:** refusing what no source uses keeps code out of slopcc that nothing would test,
  and each refusal names the construct, so a source that starts to need one shows up as
  an exact error.
- **Consequences:** `slopcc-parse` and `slopcc-sema` read every source again. Code generation for these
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
  11. *Modes other than `-E`* (14b: `--dump-tree`; 14c: `-fsyntax-only`, `--dump-types`)
      refuse a main file whose name ends in `.S` before they read it: `only -E reads
      assembly source (.S): FILE` and the usage text, exit status 2. Assembly is not C,
      and no mode assembles yet. Alternative: read the file as C, whatever its name. GCC
      assembles a `.S` file even with `-fsyntax-only`.
- **Why:** `$` is AT&T syntax for an immediate operand, so directly before a name it does
  not belong to the name. After a name it could, and there item 14's reason holds: slopcc
  reports it and does not split one word silently. The file name already says which
  language it is.
- **Consequences:** no build rule or command form changes. `pp->assembly` (`slopcc/pp.h`)
  is set from the main file's name and reaches the lexer, the `##` check, the `-E` writer
  and the predefined macros. The `-E` output of a `.S` file reads back as the same tokens
  only as assembly, so under a `.S` name. `slopcc-diff` covers the `.S` files of
  the build, tokens and objects (docs/slopcc/README.md §6).

---

## D-221 — Preserve aggregate values across operand evaluation

- **Date:** 2026-12-20 (#367). Extends D-144 choice 7.
- **Problem:** a structure assignment represented by the destination's address
  could be read after another operand changed that object (C17 6.5.16p3).
- **Choice:** keep the existing operand order. Copy a non-fresh aggregate RHS
  before a potentially side-effecting destination, and preserve a non-lvalue
  aggregate when its array member can decay to a pointer (6.2.4p8).
  Unlike copying every assignment, this needs no new slot for ordinary
  `x = y;` or for a call argument already protected by D-144.

## D-220 — Assembly macro separation across empty arguments

- **Date:** 2026-12-20. Supersedes D-214 choice 10 (#361).
- **Choice:** preserve an empty argument's trailing gap on the previous token
  when the next token is outside the replacement. Emit these gaps in assembly
  only: merging `jmp` and `.L` changes the instruction, while adding ordinary
  spaces during C argument expansion could change stringification.

## D-219 — slopcc as a SPAM package built from source (Stage 8 #14n)

- **Date:** 2026-12-20 · **Status:** the owners' decisions below are **owner-approved**;
  the agent's choices await the owners.
- **Problem:** ROADMAP criterion 12.7: `spam build` builds a `slopcc` package, and a
  recipe that names it as its build dependency builds a C program in QEMU that runs. The
  build sandbox (D-112) holds no compiler and has no network, so the first compiler must
  come from somewhere.
- **Owners' decisions** (questions 318 to 327, relayed by the project member who forwards
  the owners' decisions, 2026-12-19):
  - 318.a: the first compiler is a starting package with a name of its own, made by the
    ordinary build outside the sandbox and signed with `spam package`; the `slopcc`
    recipe names it as its build dependency.
  - 319.a: it holds stage 2, the tools slopcc compiled itself (D-152).
  - 320.a: the four tools, `libsloplibc.a` and `start.o` built in the sandbox must be
    byte-identical to stage 2 of the ordinary build; any difference fails the test.
  - 321.a: the packaged tools are built without optimisation.
  - 322.a: no search path is built; recipes write full paths.
  - 323.a: the QEMU test shows the whole chain: the starting package in a test
    repository, `spam build` of `slopcc` from source, its publication there, a second
    recipe that builds a C program with it, which is installed and run.
  - 324.b: that program is a real one of Slopinux, byte-identical to the ordinary slopcc
    build's.
  - 325.a: the test is part of `make run-tests`.
  - 326.b: once the test passes, the packages go into the live test repository. Agents
    hold no signing key and upload nothing: a key holder does it.
  - 327.b: `slopcc -c` runs the `slopas` beside it (built in 14i, D-145 choice 2), so the
    four tools are in one directory.
- **Choice:** README §20. `make slopcc-packages` puts the packages and the recipes
  together; `make run-test-slopcc-package` is the test. SPAM, its sandbox and slopcc are
  unchanged: both recipes work with what was there. The agent's choices:
  1. **Names and versions.** `slopcc-bootstrap` (the owners' example), `slopcc` and
     `slophello`, each version 0.1.0, MIT, for `x86_64`. slopcc has no version number of
     its own yet. Alternatives: (a) as now; (b) a version taken from the date or the
     commit; (c) 1.0.0, as the live repository's `hello`.
  2. **The recipes are in `spam/recipes/NAME/`**, without two things that follow from
     the tree and would otherwise drift from it: the source archive's SHA-256 and the
     lists of objects in link order, which `make slopcc-packages` fills in from the
     archive it makes and from the Makefile's variables. Alternatives: (a) as now; (b)
     complete recipes in the repository, changed by hand with every change of a source;
     (c) the script generated whole from stage 2's recorded commands.
  3. **The source archive of `slopcc`** holds the 240 sources and headers stage 2 is built
     from and `LICENSE`: no test, no makefile, no other component. Alternatives: (a) as
     now; (b) the whole repository as `git archive` writes it.
  4. **The starting package holds the four tools only.** 319.a says "the tools", and the
     recipe compiles its own C library. Alternative: also the library and the headers,
     which would make it a complete second compiler package.
  5. **The `slopcc` package** has `bin/` (the four tools), `lib/` (`libsloplibc.a`,
     `start.o`) and `include/` (sloplibc's public headers), and no licence text or
     documentation, like `hello` and `slopfetch`. Alternative: `share/licenses/slopcc/`
     as in the `rust` package (D-169).
  6. **Build dependencies are named without a version** (`slopcc-bootstrap`, `slopcc`), so
     the newest one is used. Alternative: an exact version (`slopcc-bootstrap@=0.1.0`).
  7. **More is compared than 320.a asks**: every entry of both packages (names, types,
     permissions, content), so the headers and modes too, and nothing extra.
  8. **The test repository** is a directory in the guest that the user made and signed
     with the real publisher commands and keys generated there, as in
     `run-test-spam-build` (D-139); no network and no server. The starting package is
     signed in the guest with that suite's fixed test key.
  9. **The test** is the second suite of `spam-build-selftest`, chosen by what is in the
     image. It runs last in `make run-tests`, after `.WAIT`, as the other suites that
     need the slopcc build. Its deadline is 390 s by D-081's rule. Alternative: a
     self-test program of its own, with a second copy of the first one's helpers.
  10. **What is prepared for 326.b:** three trees for `spam package`, so that a key
      holder signs on any Linux host and no key enters a build. A package signed this way
      is not marked as built locally (`[local-build]`, D-133); its files are those the
      test requires `spam build` to make. Alternative: the key holder runs `spam build` on
      the two recipes inside Slopinux, with the key in that system; the packages then
      carry the mark.
  11. **`slophello` is prepared too**, because 326.b says "the packages of 14n". The live
      repository has the same program, built by GCC, as `hello` 1.0.0. Alternative:
      publish the two compiler packages only.
  12. **The starting package in the test is not stage 2 byte for byte** (added after the
      review of PR #387). As first written the suite passed a `slopcc` recipe that copied
      the four tools instead of compiling them, because stage 2 was both the input and the
      expected result. The test now adds one zero byte to the end of each tool before it
      signs the starting package; an ELF loader does not read it. A copied tool then
      differs from stage 2, and a compiled one does not. The trees prepared for 326.b are
      not touched. The test also builds a recipe that only copies, and requires each of
      its four tools to differ from stage 2. Alternatives: (a) as now; (b) stage 2 with
      `-O1` as the test's starting package, another real compiler but not the one 319.a
      names; (c) a search of the recipe's text for copies.
  13. **Reproducibility** is checked in `slopcc-libc-repro`, the last target of `make
      check`, which already makes the slopcc build twice: it now also makes
      `slopcc-packages` in both and compares their `SHA256SUMS`. That adds stage 2 without
      optimisation to each build. Alternative: no standing check.
- **Why:** the owners' answers as written, with SPAM's existing commands, formats and
  test repository; no new mechanism, flag or file format.
- **Consequences and limits:**
  - The compiler is in no image and no default profile; it is there for a build that
    names it.
  - The comparison shows that this source, built by this starting package, gives stage 2.
    It holds when both come from the same tree, as here. After a change of slopcc's code
    generation an older starting package gives a working compiler that can differ from
    stage 2 until it has built itself once more.
  - The starting package is trusted as any binary is: the test shows that it reproduces
    itself from source, not that the GCC-built stage 1 it descends from is honest.
  - slopcc does not link, so recipes call `slopld` with `start.o` and `libsloplibc.a`.
  - Slopinux has no `make`: the recipe compiles the files one after another in a slopsh
    script.
- **Evidence (2026-12-20, dev container under Rosetta, QEMU with TCG):** 49 checks PASS
  in 96 s, of which `spam build slopcc` took 74 s and the copying recipe 2.4 s; 63 entries
  of `slopcc` and 2 of `slophello` identical. With `-O1` written into the recipe, and with
  one byte of the expected `libsloplibc.a` changed, the first version (42 checks, 75 s)
  failed and named the files. With the recipe's `program` function copying the tools, the
  first version passed and the present one fails, naming the four tools. Two clean
  `slopcc-packages` builds gave the same `SHA256SUMS` (64 s each, side by side, after the
  slopcc build).

## slopcc-001 — The command `cc` compiles and links in one step

- **Date:** 2026-12-22 · **Status:** the owner decided where it lives and its name (issue
  #469); the choices below are the agent's, within the issue's proposal.
- **Problem:** building a program took a `slopcc` and a `slopld` command with four
  explicit paths. `slopcc -o hello hello.c`, what most people try first, is refused.
- **Owner decisions (2026-12-22, issue #469):**
  1. A separate small command; `slopcc` stays unchanged, and item 16 of D-095 (no default
     include directories) still applies to it.
  2. Its name is `cc`.
- **Choice:** README §21. `cc` runs the tools beside it and finds the headers, `start.o`
  and the library in the directory above.
  1. **Without `-o`** a program is `a.out` and an object the source's base name with `.o`,
     as POSIX has it for its C compiler command.
  2. **Intermediate files are in memory** (D-145's way for `slopcc -c`). Alternative: a
     temporary directory, which needs a place to write and signal handlers and is still
     left behind by SIGKILL. The cost is `/proc/self/fd/N` in the tools' messages, which
     `cc` explains.
  3. **It stops at the first failure** and returns that tool's status, so there is one.
  4. **It refuses to write over an input**, and with `-c` to write two objects to one name.
     `slopld` cannot see that the output is a `.c` file of the same command.
  5. **`slopcc-bootstrap` does not get it** (D-219 choice 4: the four tools only). The
     `slopcc` package does, as version 0.1.1: 0.1.0 is in the live `dev` repository without
     `cc`, and one version must not name two packages.
  6. **Stages 2 and 3 build it**, because the package test compares the package with
     stage 2. The tools that make a stage are still four.
- **Limits:** no `-l`, `-L`, shared libraries or other compilers' options: a build script
  that passes `-O2`, `-g` or `-Wall` to `cc` gets a usage error.
- **Evidence (2026-12-22, dev container under Rosetta, QEMU with TCG):** `slopcc-cc-test`
  702 checks, and 700 on stage 2's tools; `slopcc-selfhost` with `cc`: 321 files and 477
  commands the same at `-O0` and `-O1`; `slopcc-selfhost-compare-test` 26 planted
  differences; `run-test-slopcc-package` 57 checks in 98 s, so its deadline is now 420 s
  (D-081).
