# slopcc decisions

Decisions that apply only to slopcc. Numbers are shared with every other
decision file; the rules and the index of all decisions are in
[docs/DECISIONS.md](../DECISIONS.md).

---

## D-095 — slopcc: the original Slopinux C compiler (Stage 8 #14)

*Numbers D-088 to D-094 are allocated to parallel branches; this entry is D-095 on
purpose and is not renumbered.*

- **Date:** 2026-12-06 · **Status:** the owner decisions below (1–7, and the answers
  8–17 to the follow-up questions) are **owner-approved** (answered by the owner on
  2026-12-06; 8–17 relayed by the project member who forwards the owner's decisions).
  The engineering design is the agents' (within those decisions). ROADMAP.md Stage 8
  criterion 12 and sub-items 14a–14n follow the answers; the wording the agents added
  to make them testable is **proposed and awaits the owner's confirmation** (listed
  in docs/slopcc/README.md §7).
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
  the real build's compile commands (docs/slopcc/README.md §4, §5).
- **Second review round of the 14a pull request (2026-12-12, agent; work resumed after
  the pause of 2026-12-07):** (1) a line splice can leave `??` before a trigraph
  character inside a literal after phase 1 (`"?\`+new-line+`?="` is `"??="`); the `-E`
  writer wrote it verbatim, so the output preprocessed again changed the value (`"#"`).
  It now writes such a `?` as `\?` inside literals (`"?\?="`, same value; a `#pragma`
  body outside literals gets a space, file names in markers and `__FILE__` get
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
  docs/slopcc/README.md §5. An independent review of the round (2026-12-12) added the
  case `trigraph-file-name` (every trigraph a splice can leave in a `#line` file name);
  the code is unchanged.
- **Open points:** none of the questions asked is open. The archiver's name and the
  wording the agents added to the criteria (how "slopcc alone" is proven, which
  `libsloplibc.a` the self-hosting stages link, how the optimisation gain is
  measured, the diagnostics without a location, the C17 6.10.8.3 feature macros, the
  order of the sub-items) are proposals awaiting the owner's confirmation, listed with
  the current state and the alternatives in docs/slopcc/README.md §7.
- **Consequences:** sloplibc's sources stay as they are (answer 10: slopcc supports
  what they use). `make check` gains `slopcc-test`, `slopcc-diff` and `slopcc-fuzz`;
  `repro-check` and `make analyze` cover slopcc. The 14a differential test uses the
  build compiler (`$(CC) -E`) with the real build's options as the reference.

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
- **Why:** `$` is AT&T syntax for an immediate operand, so directly before a name it does
  not belong to the name. After a name it could, and there item 14's reason holds: slopcc
  reports it and does not split one word silently. The file name already says which
  language it is.
- **Consequences:** no build rule or command form changes. `pp->assembly` (`slopcc/pp.h`)
  is set from the main file's name and reaches the lexer, the `##` check, the `-E` writer
  and the predefined macros. The `-E` output of a `.S` file reads back as the same tokens
  only as assembly, so under a `.S` name. `slopcc-diff` covers the `.S` files of the build, tokens and objects
  (docs/slopcc/README.md §5).
