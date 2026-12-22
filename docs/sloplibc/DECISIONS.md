# sloplibc decisions

Decisions that apply only to sloplibc. Numbers are shared with every other
decision file; the rules and the index of all decisions are in
[docs/DECISIONS.md](../DECISIONS.md).

---

## D-013 — Single-threaded first-fit heap on brk(2)

- **Date:** 2026-12-01 · **Status:** accepted; superseded in part by D-121 (placement,
  free lists, debug header size, corruption checks)
- **Problem:** Stage 2 needs `malloc`/`calloc`/`realloc`/`free`; the kernel offers `brk` and
  `mmap`.
- **Options:** a `brk`-based arena; per-allocation `mmap`; a size-class/thread-cache design.
- **Choice:** one process-wide arena grown with `brk(2)` in 64 KiB chunks, a first-fit free
  list with 32-byte headers, 16-byte payload alignment, splitting and neighbour coalescing
  (the tests added with this decision cover split adjacency, odd-size alignment, forced
  realloc moves and shrinks, zeroing, ENOMEM and coalescing). Memory is never returned to
  the kernel. `malloc(0)` returns NULL; `free(NULL)` is a no-op; an invalid `free()` is a
  silent no-op in the default build.
- **Debug mode:** building `stdlib.c` (since D-121 `sloplibc/src/malloc.c`) with
  `-DSLOP_MALLOC_DEBUG=1` (targets
  `malloc-debug`, `libc-test-debug`) uses 48-byte headers that also store the exact
  requested size, so guard canaries cover the alignment slack as well as the bytes past the
  request. Freed payloads are poisoned, coalescing is skipped so each freed block keeps its
  poison, and calls scan free blocks for writes. A canary overwrite, a double free, a write
  into freed memory, a `realloc` of a freed pointer or an invalid free aborts with a
  diagnostic and status 134. `scripts/tests/malloc-debug-test.sh` proves every case, and the
  full `libc-test` suite runs against both allocator builds.
- **Why:** smallest auditable design that satisfies the Stage 2 API, needs one syscall and
  no address-space layout work, and behaves the same in the host test and in QEMU; the
  opt-in debug build keeps the default allocator small while making the failure modes
  testable.
- **Consequence:** neither mode is thread-safe and the heap never shrinks. The default
  build has no canaries or poisoning (only the opt-in debug mode detects corruption); a
  double free after the block has already been reused is still invisible, since a
  quarantine is not implemented. A size-class/`mmap` allocator with always-on checks is
  future work once threads or untrusted parsers need it.

## D-014 — Strings and ctype: "C" locale only, defined out-of-range behaviour

- **Date:** 2026-12-02 · **Status:** accepted; `strtok` storage superseded by D-159.
- **Problem:** Stage 2 #3 needs `<string.h>` string functions and `<ctype.h>`. The
  standard leaves several things to the implementation: locales, what the `is*` functions
  do with an argument that is neither `EOF` nor an `unsigned char` value (undefined
  behaviour in C17 7.4p1), and how `strtok` keeps its position.
- **Options (ctype):** a 257-entry lookup table indexed by `c + 1` (out-of-range values
  read outside the table unless checked); plain range comparisons; locale support.
- **Choice:**
  - Only the "C"/POSIX locale exists. Classification is ASCII; bytes 128–255 belong to no
    class. No `setlocale`, no `_l` variants.
  - The `is*` functions are range comparisons, return 1 for true and 0 for false, and
    return 0 for every argument outside `EOF` and 0..255; `tolower`/`toupper` return such
    an argument unchanged. Functions only, no macros.
  - String functions compare bytes as `unsigned char` (C17 7.24.4p1). `strstr` is the
    plain O(n·m) search. None of them can fail, so none sets `errno`; NULL arguments stay
    undefined behaviour, as in the standard, and are not checked.
  - `strtok` keeps its position in one static pointer: not thread-safe, not reentrant
    (two strings cannot be tokenised in interleaved calls). `strtok_r` is added when a
    component needs it.
- **Why:** range tests cannot index out of bounds, so the undefined case becomes a
  harmless defined one at no cost; no component needs a locale; the simplest search is
  enough until a component shows a hot path.
- **Evidence:** `tests/sloplibc/libc-test-ctype.c` checks all fourteen functions for every
  value from `EOF` to 255 against reference character lists taken from the standard (not
  code ranges) and checks seven out-of-range values; `tests/sloplibc/libc-test-string.c`
  covers each string function including guard bytes, unsigned comparison, the NUL in
  `strchr`, partial matches in `strstr`, and `strtok` state across calls and delimiter
  changes. Both run in `libc-test` on the host (both allocators) and as `/init` in QEMU.
- **Consequence:** byte-oriented ASCII only; UTF-8 text is handled as opaque bytes. Any
  future locale or wide-character support needs its own decision.

## D-015 — stdio: buffering rules, exact printf, close-on-exec streams

D-162 adds stream synchronization and child handling at process copy.

- **Date:** 2026-12-02 · **Status:** accepted. A first version left floating point out;
  the owner decided on PR #9 that printf must have it, exactly rounded, in the same PR.
- **Problem:** Stage 2 #4 needs `<stdio.h>` on top of the new file wrappers. C and POSIX
  leave the buffering of the standard streams, the flush at exit, `%p`/`%s(NULL)` output
  and the inheritance of descriptors to the implementation. Floating-point conversion
  must be exact, which a naive multiply-by-10 loop in `double` cannot achieve.
- **Choices:**
  - **Streams.** One `malloc` holds a stream and its `BUFSIZ` (4096) buffer; `fopen`
    allocates before opening, so a failed allocation leaves nothing to undo. `stdin` and
    `stdout` have static buffers; `stdout` is line buffered whether or not it is a
    terminal (no `isatty` yet), `stderr` is unbuffered, files are fully buffered.
    Refilling `stdin` first flushes pending `stdout`, so prompts appear. The EOF
    indicator is sticky until `clearerr` (C17 7.21.7.1). Switching an update stream
    from reading to writing seeks back over the read-ahead (unseekable streams drop it);
    writing to reading flushes. Pending output is dropped on a write error, with the
    error indicator set. Writes are retried on `EINTR` and short counts; a write that
    returns 0 is reported as `EIO` instead of looping.
  - **Exit flush.** After `main` returns, the startup code calls `slop_exit_flush`, a
    function pointer stdio sets the first time it buffers output or opens a stream.
    Binaries without stdio therefore do not link it (`slophello` stayed at 994 bytes
    of text). `_exit` never flushes. `exit()` (Stage 2 #5) must call the same hook.
  - **Close-on-exec.** Every `fopen` sets `O_CLOEXEC` (ARCHITECTURE.md §6: children
    inherit only intended fds). No `e` mode letter is needed. New files get
    `0666 & ~umask`, as C and POSIX require of `fopen`. Callers that need tighter
    permissions use `open` with an explicit mode.
  - **Modes.** `r`/`w`/`a`, then `+`, `b` (ignored) and `x` (with `w` only), each at
    most once and in any order; anything else fails with `EINVAL`.
  - **printf.** Supported: flags `-+ #0`, width and precision (digits or `*`),
    lengths `hh h l ll j z t`, conversions `d i u o x X c s p %` and, for `double`,
    `f F e E g G a A` (with `l` accepted and ignored, C17 7.21.6.1p7). Each call
    validates the whole format first, so an unsupported or malformed conversion fails
    with `EINVAL` before any byte is written. Each conversion's full length is known
    before it is written, so a width, precision or result above `INT_MAX` fails with
    `EOVERFLOW` before output (a stream never gets 2 GiB of padding first). `%s` of NULL
    prints `(null)`, and `%p` prints `0x` plus lowercase hex (`0x0` for NULL). The
    declarations carry GCC's `format` attribute, so callers get compile-time checks.
  - **Not supported, deliberately:**
    - `%n`: it writes through a pointer and is a classic format-string attack vector.
    - Wide characters (`%lc`, `%ls`): sloplibc has no wide-character support.
    - Flags on `%%`.
    - `L` (`long double`): the x87 80-bit format would need its own extraction and a
      big integer about sixteen times larger, and no component uses it. `L`, and any
      length other than `l` on a float conversion, fails with `EINVAL`.
    - **Owner decision, 2026-12-03:** these exclusions are accepted for now (Stage 2
      criterion 1). They are revisited if a component needs one of them.
  - **Floating point is exact.** A finite double is m x 2^e. Its decimal expansion is
    computed exactly: an integer part m x 2^e, and a fraction frac x 5^k / 10^k, which
    has exactly k digits. This uses a base-10^9 big integer of up to 90 limbs, built on
    64-bit arithmetic only (no `__int128`, so no libgcc helpers). The digit string is
    rounded once at the requested position, half to even on exact ties, the
    round-to-nearest rule glibc also follows. `%g` rounds to P significant digits
    once, and that result serves both its styles. `%a` rounds dropped mantissa bits
    half to even, prints the shortest exact form by default and prints subnormals as
    `0x0.xxxp-1022`. Infinity and NaN print `inf`/`nan` (upper case for `F E G A`),
    keep their sign and are never zero padded. No floating-point arithmetic is used
    anywhere.
  - **Deviation from glibc, following C17:** glibc's `%#g` drops the trailing zeros
    that `#` requires when rounding carries into a new digit. For example, 999999.5
    prints as `1.e+06` instead of `1.00000e+06`. Slopinux prints what C17 7.21.6.1
    specifies, which CPython also prints.
- **Why:** integers, strings and pointers cover what Stages 3–6 print; floating point is
  there because the owner requires a complete printf, and it is exact because anything
  else gives different output from every other C library for some inputs. Validating
  first means a format nobody supports can never produce half a line.
- **Evidence:** `tests/sloplibc/libc-test-printf.c` and `libc-test-stdio.c` run on the
  host (both allocators, plus the limited-memory run for `fopen` `ENOMEM`) and as `/init`
  in QEMU. `scripts/tests/libc-test.sh` feeds a fixed stdin, compares stdout byte for
  byte (line buffering, prompt flush, flush after `main`) and checks that stderr is
  unbuffered. `/dev/full` (`ENOSPC`) and `/proc/self/fdinfo` (`O_CLOEXEC`) are checked
  on the host only. `tests/sloplibc/libc-test-float.c` checks 10,561 generated cases
  (`printf-float-cases.h`, data only):
  - edge values against 77 formats;
  - precisions up to 1100;
  - every flag set, width and precision for each float conversion.

  The expected strings come from glibc, cross-checked against CPython for f/e/g; the
  4 marked cases are the `%#g` deviation above. A scratch differential run compared
  4.2 million random cases with glibc. Every mismatch was that `%#g` class, and CPython
  agreed with Slopinux on each. Mutation checks: of 30 injected bugs in streams and
  integer printf, 27 were caught (two equivalent survivors); a `%.Ns` over-read, the
  third survivor, is now caught by a guard page. All 17 genuine bugs injected into the
  float path were caught.
- **Consequences:** not thread-safe. `getchar` on a terminal sees whole lines (kernel
  canonical mode), as everywhere. No `fseek`/`ftell`, `setvbuf`, `fgets`, `ungetc`, `fileno`
  or `perror` yet: each arrives with the first component that needs it.
  Update (2026-12-22, D-198): `fileno` now exposes the descriptor of a live
  stream for `xxd`'s identity check. The stream retains ownership.

## D-016 — Environment, termination, exact maths and time with time zones

- **Date:** 2026-12-02 · **Status:** accepted. The owner set the scope of Stage 2 #5
  on 2026-12-02: "basic maths" means the functions with one exact result, and "time
  interfaces" means the full set, with time zones. D-159 supersedes the
  single-threaded calendar and time-zone storage policy.
- **Environment.** D-160 adds synchronization and managed result retention.
  - `getenv` matches whole names only.
  - The first `setenv` copies `environ`'s pointer array to the heap and records which
    strings it allocated; only those are ever freed.
  - If the program assigns `environ`, the next `setenv` copies the new array and
    keeps the old managed one, because the program may restore it. Freeing it made
    the debug-allocator run crash.
  - `unsetenv` removes every duplicate in place and never allocates.
  - An empty, NULL or `=`-containing name, or a NULL value, fails with `EINVAL`.
- **Termination.** D-163 adds concurrency and TLS destruction.
  - `exit` runs up to 32 `atexit` handlers (C17's minimum) in reverse order of
    registration, then the stdio flush hook (D-015), then `_exit`. A handler
    registered during `exit` is the newest, so it runs next (C17 7.22.4.4).
  - Returning from `main` goes through `exit` (C17 5.1.2.2.3).
  - `abort` unblocks SIGABRT and raises it with `tgkill`. If the process survives,
    it resets SIGABRT to `SIG_DFL` and raises it again. If the signal still cannot
    kill it (PID 1), it falls back to `_exit(127)`, which a parent can tell apart
    from a SIGABRT death (134).
  - `abort` does not flush stdio. It lives in its own object, so programs that never
    abort do not link it.
- **Maths (exact basics).**
  - `fabs copysign floor ceil trunc round fmod sqrt fmin fmax`, `abs labs llabs div
    ldiv lldiv`, and the classification macros and constants.
  - The functions work on the IEEE 754 bit pattern: `fmod` is exact integer long
    division of the mantissas, and `sqrt` is SSE2 `sqrtsd` (correctly rounded by
    IEEE 754).
  - `fmin`/`fmax` ignore a quiet NaN, return a quiet NaN for a signaling one (IEEE
    754-2008 minNum/maxNum), and order −0 below +0 (C17 F.10.9.2's ideal).
  - `math_errhandling` is 0: errno is never set; a domain error returns NaN.
  - Not provided: transcendental functions and `float`/`long double` variants. They
    come when a component needs them.
  - **Owner decision, 2026-12-03:** transcendental maths will be useful later, so it is
    not left out. It becomes Stage 2 #8, the next task after the Stage 2 #7 pull
    request merges. Its scope (which functions, which types, the accuracy target) is
    set when the task starts, in a new decision entry.
- **Time.**
  - **Functions:** `time clock clock_gettime nanosleep sleep difftime gmtime(_r)
    timegm localtime(_r) mktime strftime tzset` and `tzname`/`timezone`/`daylight`.
    `struct tm` has the POSIX.1-2024 `tm_gmtoff` and `tm_zone`. All state is static:
    single-threaded.
  - **Zone selection:** `TZ` unset reads `/etc/localtime`; `""` is UTC; `:name` is a
    file only; anything else is a file if one loads, else a POSIX TZ string.
    Anything that fails gives UTC, with `tzname` "UTC".
  - **Zone files:** absolute, or relative to `TZDIR` (default `/usr/share/zoneinfo`,
    the location tzdata tools expect, ARCHITECTURE.md §7). A relative name with a
    `..` component is refused.
  - **TZif files** (RFC 8536, versions 1–4) are hostile input:
    - every count, index, offset (within ±26 h), isdst/isstd/isut value,
      abbreviation and footer is validated;
    - leap-second ("right/") files are refused;
    - fixed tables are enforced: 256 types, 2,000 transitions, 512 abbreviation
      bytes, 64 KiB per file.

    They are parsed in C rather than Rust (AGENTS.md §4): the format is small and
    fixed-layout, and fuzz and limit tests cover it.
  - **POSIX TZ strings** allow quoted `<...>` names and RFC 8536's −167..167-hour
    rule times. A DST name without a rule uses `M3.2.0,M11.1.0`.
  - **Rules are evaluated as DST periods** (corrected after the PR #10 review). Each
    year k has one period:
    - [start_k, end_k) when the end comes after the start;
    - [start_k, end_k+1) when it comes before (southern hemisphere).

    t is in DST if any period covering years k−2..k+1 contains it. Overlapping or
    touching periods merge, so an end that runs past the next year's start cannot cut
    that year short, and RFC 8536's all-year DST stays DST. The first version took
    the latest start-or-end instant instead. With rules like `EST5EDT,0/0,J365/26`,
    that reported standard time for most of the year.
  - **`mktime`** collects every offset in effect within two days of the wall-clock
    time and keeps those that map back to it:
    - A `tm_isdst` hint picks among them. If none has that flag, the hint is presumed
      true: the nearest offset with that flag within 536 days, else an hour ahead
      (DST) or behind (standard).
    - Without a hint, a repeated time gives the earliest instant, and a skipped time
      uses the offset from before the gap.
  - **Caching:** an explicit `tzset()` always re-reads the zone. The implicit calls in
    `localtime`/`mktime` re-read only when `TZ` changes.
  - **`strftime`:** the C17 conversions plus POSIX `%s`, and E/O modifiers. Unknown
    conversions are copied literally. Out-of-range `tm_wday`/`tm_mon` print `?`.
    `gmtime` names its zone "UTC".
- **Where Slopinux follows the standards and glibc does not.** Each case is
  hand-tested:
  - all-year DST (RFC 8536 §3.3.1);
  - a footer with no transitions (the footer applies, §3.2);
  - time type 0 before the first transition (§3.2);
  - POSIX rules in years before 1970 (glibc does not apply them);
  - rule periods that cross 1 January, and rules whose start and end swap order
    between years: glibc evaluates each UTC calendar year on its own, so it reports
    standard time where a period that began earlier (or starts before 1 January)
    is still running;
  - `%C` for years below 1000 (two digits, C17 7.27.3.5);
  - `daylight` for a zone whose only DST type precedes its transitions;
  - `mktime` without a hint on repeated or skipped times. glibc's answer there
    depends on earlier calls; ours is deterministic.
- **Evidence:** `libc-test-env.c`, `libc-test-math.c` and `libc-test-time.c` run on the
  host against both allocators and in QEMU.
  - **Generated tables (data only):**
    - `math-cases.h`: 5,282 cases from glibc's libm;
    - `time-cases.h`: 24 zones with 1,168 `localtime`, 1,456 `mktime`, 324 `gmtime`
      and 261 `strftime` cases from glibc. Its TZif files were built from invented
      zone data, so no tzdata is copied.
  - **Script-checked host modes:** `exit`/`atexit`/return-from-main, and `abort` with
    SIGABRT normal, blocked and inherited-ignored.
  - **Scratch differential run:** 3 million random maths cases against glibc. The
    first pass found 22 `fmin`/`fmax` signaling-NaN mismatches, which were fixed;
    afterwards there were 0.
  - **Random POSIX rules** (scratch, after the PR #10 fix): 10,000 rules (M/J/n dates,
    rule times up to ±167 h) over 400,000 instants from 1971 to 2100 against glibc.
    822 differ, and every one is classified: 810 come from rules whose start and end
    swap order between years, and 12 lie within hours of 1 January. For the review's
    three rules, 8 of 15,000 instants differ, all at 1 January.
  - **Hostile input:** 19 targeted TZif corruptions, well-formed files one step past
    each table limit (and one inside), and a 4,200-file fuzz loop.
  - **Mutation checks:**
    - environment and termination: 12 bugs, 10 caught; the 2 survivors are leaks no
      test sees;
    - maths: 11 bugs, 9 caught; 2 equivalent;
    - time: 28 bugs, all caught; 7 more on the rule-period fix, all caught after two
      year-range tests were added.
- **Consequences:**
  - `EINTR` paths (`sleep`'s remaining time) are untested until signals exist.
  - Leap-second zones fall back to UTC.
  - The heap-exhausting tests must run last in `libc-test`: after them, the debug
    allocator re-checks every freed byte on each call.

## D-017 — UBSan trap build of sloplibc and its test suite

- **Date:** 2026-12-03 · **Status:** accepted.
- **Problem:** Stage 2 criterion 5a asks for the libc test suite to run with undefined-
  behaviour checks, without linking a sanitizer runtime (`libubsan` is a third-party
  runtime library and would fail the ELF audit).
- **Options:**
  1. Instrument only the test sources: cheap, but the code under test (sloplibc) would
     run unchecked.
  2. Rebuild sloplibc and the test suite with the checks, as a separate library and
     binary used only for testing.
  3. Provide Slopinux's own `__ubsan_handle_*` functions to print diagnostics: more
     useful messages, but more code in the libc for a test-only feature.
- **Choice:** option 2. Flags (`UBSAN_FLAGS` in the Makefile):
  `-fsanitize=undefined,float-cast-overflow -fsanitize-trap=all`. Every check becomes an
  inline `ud2`, so a hit ends the program with SIGILL (status 132) and no runtime is
  needed. `float-cast-overflow` is added because a double-to-integer conversion out of
  range is undefined in C17 and GCC's `undefined` group leaves it out.
  `float-divide-by-zero` is not enabled: Annex F defines it (infinity or NaN), and the
  maths code relies on that.
- **Outputs:** two instrumented libraries, one per allocator, so the debug allocator's
  `SLOP_MALLOC_DEBUG` code is checked too:
  - `build/lib/libsloplibc-ubsan.a` (default allocator): `build/bin/libc-test-ubsan`
    (same tests and script modes as `libc-test`), `build/bin/ubsan-trap` (one probe per
    kind of check) and `build/sloplibc-test-ubsan-initramfs.cpio`, booted by
    `make run-test-libc-ubsan`.
  - `build/lib/libsloplibc-ubsan-debug.a` (debug allocator): `build/bin/libc-test-ubsan-debug`
    (every `libc-test` script mode) and `build/bin/malloc-debug-ubsan` (the allocator
    corruption probes, which must still end in the allocator's own abort, 134, never in a
    trap). Like `libc-test-debug`, these run on the host only.

  All are audited and covered by `repro-check`. None goes into a runtime image.
- **Why the probe:** a passing instrumented suite proves nothing if the checks are
  silently missing. `ubsan-trap` performs signed overflow, an out-of-range shift,
  integer division by zero, an out-of-bounds index, a misaligned load, a null read, an
  out-of-range float conversion and `__builtin_unreachable`, and each must end with
  status 132. The same probe built without the flags was checked by hand on 2026-12-03:
  six modes exit 0, division gives SIGFPE (136) and the null read SIGSEGV (139), so 132
  can only come from the inserted trap.
- **Proving the library is instrumented (PR #11 review):** the probes above test only the
  probe's own code, and the test objects alone contain plenty of traps. So
  `ubsan-trap-test.sh` also:
  - runs `libc-abs`, which calls sloplibc's `abs(INT_MIN)` (the overflow happens inside
    `intmath.c`) and must end with 132;
  - requires `ud2` in both UBSan libraries (the plain libraries contain none);
  - requires every UBSan binary's linker map to load its UBSan library and no plain one;
  - checks `nm`'s exit status and output before trusting "no sanitizer symbols".

  On 2026-12-03, mutated builds were checked to fail: library objects compiled without
  the flags, the UBSan library built from the plain objects, `libc-test-ubsan` linked
  against the plain library, and a failing or silent `nm`.
- **Consequences:**
  - A trap gives no message saying which check fired; the faulting address must be
    looked up with `objdump -d` on the binary. Option 3 can be revisited if this becomes
    painful.
  - The first run found no undefined behaviour in sloplibc or its tests (761 trap sites
    in `libc-test-ubsan`).

## D-018 — Transcendental maths: scope, design and test oracle (Stage 2 #8)

- **Date:** 2026-12-03 · **Status:** accepted. The owner set the scope on 2026-12-03
  (follow-up to D-016).
- **Scope (owner decision):**
  - **Functions:** `exp exp2 expm1 log log2 log10 log1p pow sin cos tan asin acos atan
    atan2 sinh cosh tanh hypot cbrt`, and the exact helpers `frexp ldexp modf scalbn`.
  - **Types:** `double`, `float` (`…f`) and `long double` (`…l`, the x87 80-bit
    format: 64-bit significand, 15-bit exponent).
  - **Accuracy:** error below 1 ulp for every input. Equivalently, the result is one of
    the two representable numbers around the exact value. Where the exact value is
    representable (`exp(0)`, `log(1)`, `pow(2, 10)`, …), that value is returned.
  - Not in scope: the other C17 functions (`erf`, `tgamma`, `asinh`, `fma`, …), and
    `float`/`long double` variants of the D-016 basics. They come when a component
    needs them.
- **Errors and special values:** as in D-016, `math_errhandling` stays 0 and `errno`
  is never set. Special cases (infinities, NaN, signed zeros, overflow to
  `±HUGE_VAL`, underflow, `pow`'s table) follow C17 Annex F (F.10).
- **Design:**
  1. **One core per function, computed in extended pairs.** A value is an unevaluated
     sum `hi + lo` of two `long double`s, about 128 significant bits. It is built with
     error-free transformations: TwoSum (Knuth) and Dekker's product, with Veltkamp
     splitting at 2^32 + 1 for the 64-bit significand. The x87 has no FMA.
  2. **Rounding per type.** The `long double` result is the pair's rounded sum. `double`
     and `float` round that once more. Since the core's error is many orders of
     magnitude below their ulp, the second rounding stays under 1 ulp.
  3. **Algorithms:** table-driven argument reduction to a small interval, then a Taylor
     series with exact rational coefficients (`1/n!`, `1/(2n+1)`, …). No fitted
     (minimax) polynomials, so every constant can be recomputed and checked from its
     definition.
     - **Tables:** `2^(j/N)`, `log(c_j)`, `sin`/`cos` and `atan` at grid points.
     - **Trig reduction:** large arguments use Payne–Hanek reduction against a table of
       the bits of 2/π, long enough for the largest `long double` exponent, in 64-bit
       integer arithmetic. No `__int128`, as in D-015.
  4. The x87 control word must select 64-bit precision with round-to-nearest. This is
     Linux's initial state for a process. A test checks it.
  5. **Originality:** the algorithms are implemented from their published descriptions
     (Knuth TAOCP vol. 2 §4.2.2; Dekker 1971; Payne & Hanek 1983) and from C17 Annex F,
     not ported from any libm.
- **Test oracle:** `tests/sloplibc/gen/gen-math-transcendental.py`, a build-time Python
  tool using only the standard library's `decimal` (about 600 bits of precision, with
  π computed to the needed length).
  - **Per case:** the generator stores the two representable neighbours of the exact
    value in each type; for exact cases both are the same value.
  - **Cross-check:** it compares its results with the host glibc libm (through
    `ctypes`) and stops on a disagreement over 1 ulp, so a bug in the oracle is caught
    by a second, independent implementation.
  - **The generator is kept in the repository**, unlike the D-015/D-016 table
    generators. This oracle is our own arbitrary-precision code, so it must be
    reviewable and re-runnable. The data is still committed, and `make check` does not
    run Python against libm.
- **Outcome (2026-12-03):** all functions in scope are implemented and pass 16,962
  generated cases in all three types, on the host, under UBSan (both allocators) and in
  QEMU. Each function group was also checked by mutation: deliberately broken builds
  (too few series terms, missing table low parts, a narrow 2/pi window, wrong
  quadrant or parity, unscaled squares, a cancelling formula) must fail the table.
  - **Bugs found by the cases and fixed before commit:** `log` of the top binade
    (`ld_pow2(-16383)` out of range), `atan(LDBL_MAX)` (Veltkamp split overflow),
    `hypot(-0, 0)` (an abs helper that kept -0), and an argument-evaluation-order bug.
  - **Oracle bugs found by the glibc cross-check or exactness asserts:** decimal
    conversions rounding to the default 28-digit context (`scaleb`, unary minus), a
    float-seeded integer root, a non-representable "double" argument, loose error
    bounds near 1. A representability guard on every case input now stops the generator
    on the last kind.
  - **Limits:** a within-1-ulp table cannot see internal errors below about half an ulp
    (the pairs' low parts of some constants are not needed for faithful results). Speed
    was not a goal: 0.6-1.4 µs per call (STATUS.md).

## D-049 — Shared configuration parser syntax and limits

- **Date:** 2026-12-04 · **Status:** implemented (Stage 6 #6).
- **Problem:** slopinit parses `key = value` unit files and Stage 6 #7 adds
  `/etc/slop/sloplog.conf`. Two hand-written parsers would drift in whitespace,
  comments, limits and diagnostics, and a config file is external input to PID 1.
  The parser needs one documented syntax, bounds that cannot be exhausted by a hostile
  file, and a duplicate-key policy that keeps slopinit's repeated keys working.
- **Choices:**
  - One parser in sloplibc: `slop_config_parse_file` (bounded whole-file read) and
    `slop_config_parse_buffer` (same syntax over memory), both in `slopconfig.h` with a
    line callback. There is no static state.
  - Syntax: `key = value`, split at the first `=`; spaces, tabs and a trailing CR around
    the key and value are trimmed. A line whose first non-blank character is `#` is a
    comment, as is a blank line. An inline `#`, a `=` inside the value and quotes are
    ordinary value bytes: there are no escape sequences, quoted strings or environment
    expansion.
  - Bounds: a file is at most 65,535 bytes (`SLOP_CONFIG_MAX_FILE`, the 64 KiB unit
    buffer minus its terminating NUL) and a line is at most 4,096 bytes without its
    newline (`SLOP_CONFIG_MAX_LINE`). Over-long files fail with `E2BIG`, over-long lines
    with `EOVERFLOW`. Embedded NUL bytes, empty keys and lines without `=` fail with
    `EINVAL`. A missing/unreadable file reports the open/read error.
  - The file must be a regular file after `fstat`. Symlinks are followed (unit files may
    be linked), while a FIFO, device or directory fails without blocking; the old
    slopinit reader could block on a FIFO. This is a stricter failure for input that was
    never a valid unit.
  - Errors are `path:line: message`; read errors name the path. The callback receives
    `path`, the 1-based line, and NUL-terminated key/value pointers that are valid during
    the call. It returns 0 to continue or non-zero to stop (parser returns 1, with the
    caller's diagnostic untouched). A parser error returns -1 with `errno` set.
  - Duplicate policy: the parser delivers repeated keys in file order and never merges
    or rejects them; the consumer owns the policy. slopinit keeps its exact rules:
    `arg`, `after`, `requires` and `description` may repeat (`description` last wins),
    every other key may appear once and a duplicate is an error at its line. The
    `sloplog.conf` reader in #7 records the same policy for its keys.
  - slopsh's per-user `.slopsh.conf` parser is not migrated: it accepts inline `#`
    comments and only `on`/`off`, so forcing it through this grammar would silently
    change accepted user configuration. It is a candidate for the Stage 7 cleanup.
- **Why:** one small grammar and one bounded reader remove a duplicated attack surface
  and give every component consistent diagnostics. Keeping repeated keys visible to the
  consumer preserves the existing unit files and lets one-shot keys reject duplicates
  with an exact line. A 4 KiB line bound is far above every valid unit line (the largest
  is a 16-name `after`/`requires` list) and the 64 KiB file bound matches the historical
  unit limit.
- **Consequences:** slopinit's unit syntax and accepted values are unchanged; only
  inputs that were never valid (embedded NUL, non-regular files) now fail explicitly.
  `/etc/slop/sloplog.conf` (#7) and later components use the same parser unless a
  DECISIONS.md entry records a different syntax. Raising either limit needs a new
  entry. The generated fuzz suite writes 10,000 deterministic inputs (seed `0x6C0F`) and
  parses them in the debug, UBSan-trap and default builds under a 90-second limit per
  build, wired into `make check` as `config-fuzz`.

  **Integration note (2026-12-05, #9):** `sloplogd`'s temporary local parser was replaced
  by this parser. `sloplog/config.c` keeps the trusted-file check and reports invalid
  values per line; a syntax error stops the file at that line after keeping earlier
  values, which is documented in D-053. The host suite checks both a value error and a
  syntax error with `file:line`.

## D-055 — The first ioctl wrapper takes a pointer argument

- **Date:** 2026-12-04 · **Status:** implemented (Stage 6 #2b).
- **Problem:** login needs `TIOCSCTTY` and the shell needs `TIOCGWINSZ`; sloplibc had no
  general `ioctl` wrapper. POSIX `ioctl` is variadic and accepts either a pointer or a
  scalar in its third argument.
- **Choice:** declare `int ioctl(int fd, unsigned long request, void *arg)`. Every caller
  passes a pointer, `NULL` for `TIOCSCTTY` (whose value is not needed), or a cast for
  `TIOCSWINSZ`. Constants and `struct winsize` are defined in `sys/ioctl.h`.
- **Why:** a fixed pointer parameter is type-checked and avoids reading a variadic
  argument as the wrong width. Slopinux has no caller that needs a non-zero scalar
  request argument today.
- **Consequences:** this is not a full POSIX `ioctl`; a future scalar request needs a
  separate helper or a new decision. The wrapper's third argument is always a pointer.

  **Integration note (2026-12-05, #9):** this entry was originally written as D-048 on
  the #2b branch; it is D-055 here because D-048 is the console-login decision. The text
  is unchanged.

## D-062 — sloplibc `errno` defines the codes its functions report

- **Date:** 2026-12-05 · **Status:** accepted (owner, 2026-12-05).
- **Problem:** Stage 2 criterion 1 requires a decision record and the owner's acceptance
  for any function left `partial`. The `errno` row had been `partial (only the constants
  used so far)` since 2026-12-01, with neither. `sloplibc/include/errno.h` defines 37
  codes; Linux defines about 130.
- **Options:** define every Linux code (with a `strerror` message and a test) now, or keep
  the subset and add codes with the first function that reports them.
- **Choice:** keep the subset. A function that reports a code adds the constant, its
  `strerror` text and a test that triggers it, in the same change. Stage 9 networking is
  expected to add the socket codes.
- **Why:** no sloplibc function can report a code that is not defined (it would not
  compile), so the subset loses nothing for Slopinux programs. Defining unused codes
  adds untested entries.
- **Consequences:** a program written for a full POSIX `errno.h` may fail to compile
  until its codes are added. Stage 2 criterion 1 is met.

## D-074 — The resolver and TCP connect become a sloplibc API for SPAM

- **Date:** 2026-12-05 · **Status:** implemented (review of PR #67, for Stage 8).
- **Problem:** Stage 8 is SPAM (D-064), the first component besides slopnet that uses
  the network, and its first Rust component calls the C sloplibc through FFI (D-065).
  The resolver lived inside `slopnet` (`resolv.c`, `dns.c`, `cursor.c`), used static
  buffers, and only `slopnet` could call it. `spam install` runs as an ordinary user.
  The review also found two `getrandom` wrappers (sloplibc and slopcrypto) and
  slopnet's own `key = value` parser next to the shared one (D-049).
- **Choices:**
  - `sloplibc/include/slopresolv.h` declares `slop_resolve`, `slop_resolve_text`,
    `slop_resolv_conf_read`, `slop_tcp_connect` and `slop_tcp_connect_addrs`
    (SLOPNET.md lists them). The functions are re-entrant: no static or global
    state, every buffer comes from the caller (a 64 KiB `struct
    slop_resolve_buffer` holds the largest TCP reply), nothing is allocated. A
    `timeout_ms` argument bounds a whole lookup. The status tells found, no such
    name, no data, server failure (an error reply or a malformed one), no reply, no
    nameservers, bad name and local error (with an errno) apart, each with a fixed
    text. `slopnet lookup`, `ping`, `connect` and `check` call these functions;
    there is one resolver.
  - `slop_tcp_connect` resolves both families and tries each address in the
    resolver's order (hosts-file order, or IPv4 before IPv6 from DNS). Each attempt
    gets an equal share of the time that is left, so a silent first address cannot
    use the whole limit. It returns a plain blocking, close-on-exec socket, or a
    negative errno, so that a later TLS layer can wrap it; TLS is not part of this.
  - The DNS parser (`sloplibc/src/dns.c`, internal header) and the bounds-checked
    cursor move into sloplibc; the cursor becomes public (`slopcursor.h`,
    `slop_cur_*`) because slopnet's netlink and DHCP parsers still use it. The DNS
    hand-made cases and fuzzing move from `slopnet-parser-test` to `resolv-test`
    (`make resolv-unit`, `resolv-fuzz`); the scripted DNS server and its cases move to
    `tests/sloplibc/` (`make resolv-host-test`), which also tests the time limit, file
    refusals and TCP connect. All run in `make check`.
  - **Safe for an ordinary user.** The hosts file and resolv.conf are read only if
    they are regular files of at most 64 KiB, owned by root or the effective user,
    and not writable by group or others; otherwise the lookup ends with a local
    error (EINVAL, EFBIG, EACCES). (The owner rule now applies only to files the
    caller names; superseded for `/etc/hosts` and `/etc/resolv.conf` by D-084.) Opening uses `O_NONBLOCK`, so a FIFO cannot hang
    the caller. No environment variable (`RES_OPTIONS`, `HOSTALIASES`, ...) is read.
    The QEMU suites run lookups and TCP connections as root and again as the Stage 6
    test account `sloptest` (a `usercheck` unit with `user = sloptest`), and check
    that the account cannot change addresses.
  - **One `getrandom`.** sloplibc's `getrandom` (sys/random.h) is the only syscall
    wrapper. slopcrypto's `slop_getrandom` keeps its contract (fill the whole buffer,
    0 or -1) as a loop over it; libc-test tests the wrapper, slopcrypto-test the loop.
  - `slopnet up` parses its files with `slop_config_parse_buffer` after reading them
    with its own ownership and symlink checks (D-072).
  - `EFBIG` joins sloplibc's errno list (D-062) for the over-large file.
- **Why:** one resolver with one set of tests; an interface a Rust caller can use
  through FFI without global state; the checks that matter once the caller is not
  root.
- **Consequences:** the resolver keeps its limits (D-073): no search domains, cache,
  EDNS or DNSSEC. A hosts file over 64 KiB is refused rather than read in part.
  Addresses from DNS stay IPv4-first; an RFC 6724 ordering is not implemented.

## D-075 — A user-database lookup that finds nothing leaves errno alone (POSIX)

- **Date:** 2026-12-05 · **Status:** implemented (#63). Replaces D-047's sentence "A missing file or entry is `ENOENT`". The rest of D-047 stands.
- **Problem:** `getpwnam`, `getpwuid`, `getgrnam`, `getgrgid` and `getspnam` (and the `slop_*_file` variants) returned NULL with `errno = ENOENT` when the database was read correctly but had no such entry. POSIX says such a lookup returns NULL and leaves `errno` unchanged. The portable `errno = 0; p = getpwnam(x); if (!p && errno == 0)` therefore reported every unknown user as an error, and a missing file looked the same as a missing entry.
- **Options considered:** keep `ENOENT` and document the deviation, or follow POSIX. Following POSIX was chosen when the open issues were assigned (the issue left both open).
- **Choices:**
  - Not found returns NULL with `errno` exactly as the caller left it: the lookups save it on entry and restore it.
  - Real failures keep setting `errno`: `ENOENT` for a missing file, `EINVAL` for a malformed entry or an invalid lookup name, `EPERM` for a file the privileged-reader check refuses, `E2BIG`, `EOVERFLOW`, `EISDIR`, `ENOMEM`, and the `open`/`read`/`close` errors.
  - `getgrouplist`-style helpers and `initgroups` are unchanged: a user in no group is not an error, and a missing `/etc/group` is `ENOENT`.
  - Every caller in the tree was audited. Callers that tell the cases apart now set `errno = 0` first:
    - slopinit's `user`/`group` resolution: "user 'x' does not exist" versus "user 'x' cannot be resolved: REASON".
    - `login`: journal reason "unknown user"/"missing shadow entry" versus "identity database error: FILE: REASON". The console message, the dummy PBKDF2 work and the 2 s delay are identical.
    - `passwd`: "the user x does not exist", "the account for uid N does not exist", or "cannot look up ...: REASON".
  - slopbox `id`/`whoami` never used `errno`; they print the number when no name is found and are unchanged. `slopuser` does not use the lookups.
- **Why:** portable code and the POSIX contract work unchanged, and a missing database file (`ENOENT`) can no longer be mistaken for a missing account.
- **Evidence:**
  - 2026-12-05, on the PR #90 branch (emulated setup of D-070): the libc suite checks `errno == 0` and an unchanged preset `EBADF` after a not-found lookup in all five functions, `ENOENT` for missing passwd, group and shadow files, and the 1 MiB file without entries; the unfixed library failed these 10 checks in every variant. `slopinit-test` (2 new checks) and `passwd-test` (2 new checks) failed before the caller changes and passed after them.
  - 2026-12-06, on the branch split out of PR #90 after its review (same emulated setup, test VM): `libc-test` in the default and UBSan builds PASS in all four runs each (the debug-allocator builds exceeded the script's 60 s per-run limit under emulation, exit 124); `slopinit-test` (137 checks) and `passwd-test` in the regular and UBSan builds PASS. On x86_64, CI run 47646766846 for PR #103 (2026-12-06, head `5eeda85`): `make check` PASS, including `libc-test` in all four builds (the debug-allocator builds too), `slopinit-test` and `passwd-test` in both builds.
- **Consequences:** a caller that wants to tell the cases apart must clear `errno` first; `pwd.h`, `grp.h` and `shadow.h` say so. No code in the tree relies on `ENOENT` meaning "no such user" any more.

## D-076 — Trusted reads of passwd, group and shadow for privileged processes

- **Date:** 2026-12-05 (first delivered on PR #90; re-delivered on its own pull request after that PR's review, 2026-12-06) · **Status:** implemented (#61). Amends D-047's bullet "Privileged callers ... must still check ownership, mode and hard-link count of the opened file; the parser checks type, not trust". The library now does that check itself for every privileged reader, on the descriptor it reads. D-048's path checks in `login` and `passwd` stay as an extra layer.
- **Problem:** since #48, `initgroups()` read `/etc/group` in trusted mode, but `getpwnam`, `getpwuid` and `getspnam` did not. Yet `login`, `passwd` and slopinit's per-service users base privilege decisions on `/etc/passwd` and `/etc/shadow`. Callers could not check the opened file (the descriptor is internal). The path checks in `login` and `passwd` were a check-then-open race, and slopinit did no check at all.
- **Options considered:**
  - `_trusted`/checked variants of every lookup: every privileged call site must remember them, and library code calling `getpwnam` bypasses them.
  - A process-wide switch set at start: forgetting it silently reads untrusted files.
  - Trusted mode keyed to the effective uid, plus the switch for test builds. Chosen.
- **Choices:**
  - A process whose effective uid is 0 always reads passwd, group and shadow in trusted mode. So does any process that called `slop_userdb_require_trusted(owner)` (`<slopuserdb.h>`). `initgroups` is always trusted, as before.
  - The check is on the opened descriptor (`fstat` after `open(O_NONBLOCK)`). The file must be a regular file owned by the trusted owner (root), not writable by group or others, with exactly one hard link.
  - For `/etc/shadow` the library also refuses any group or other permission bit (0600 or stricter). A group- or world-readable shadow has already leaked its hashes, and refusing it makes the mistake loud. Every Slopinux image installs shadow 0600 and the writers always write 0600 (confirmed below).
  - A refused file fails with `EPERM` and a reason (e.g. "/etc/shadow: untrusted file: more than one hard link", D-077), never as "not found".
  - Deliberately not checked, as for the group file since #48: the containing directory and symlinks in the path. A symlink is followed and its target is checked. `login` and `passwd` still refuse a symlinked file and an unsafe `/etc` with their own path checks (D-048). `login` now runs those checks after the lookups, so the journal names the library's specific reason.
  - `slop_userdb_require_trusted(owner)` lets the unprivileged test builds exercise the check on scratch files they own: `passwd-test` and `slopuser-test` pass their own uid. The production `passwd`, `slopuser`, `login` and slopinit pass 0.
  - With effective uid 0 the call refuses any other owner (`EPERM`) and root stays the owner, so a relaxed check can never apply in a privileged process, whatever binary it is. Trusted mode cannot be turned off.
  - Trusted callers (effective uid 0): slopinit's unit resolution and `initgroups`, `login`, setuid `passwd`, `slopuser` (including `check`), any root shell command.
  - Unchecked callers (unprivileged, informational): slopbox `id`/`whoami` run by a user, and the host unit tests that do not opt in.
- **Why:** keying the check to the effective uid makes the safe path the default for every privileged program, including future ones and library code, with nothing to forget. The switch only exists so unprivileged test builds can run the same code.
- **No image ships an accessible shadow file (asked for in the PR #90 review, 2026-12-06).** Refusing a group- or world-accessible `/etc/shadow` locks every login, so every shadow file the project produces was traced:
  - Sources: only `config/slop/login-overlay/etc/shadow` and `config/slop/stage6-overlay/etc/shadow` exist (git stores them 0644, so every builder sets the mode itself). `tests/slopinit/` supplies passwd and group, no shadow; the slopnet guest overlays have no `/etc/shadow`.
  - `scripts/make-slopinit-initramfs.sh` (the login image and its UBSan build, the only initramfs with an overlay that has a shadow file) copies overlay files as 0644 and then sets `/etc/shadow` to 0600; `scripts/mkcpio.py` stores `st_mode & 07777` and uid/gid 0 for every entry except home directories explicitly assigned through `--owner` (issue #140); the shadow file itself stays 0:0. `scripts/make-initramfs.sh` (slophello, libc-test, rust-test, spam-unit) packs one binary and no `/etc`.
  - `scripts/make-stage6-root-image.sh` sets 0600; `scripts/make-disk-image.sh --tree` sets 0600 again and chowns the whole tree to 0:0 inside fakeroot before `mke2fs -d`. This covers `build/stage6-root.img`, its UBSan build and the copies that `run-test-stage6-crash` and `run-test-userdb-recovery` boot. The probe image of `run-test-stage6-disk` has no `/etc`. Agent C saw mode 0600 in the built root image with `debugfs stat` on 2026-12-06.
  - Writers: `slopuser` and `passwd` write shadow only through `slopuser/db.c`, always with mode 0600: `stage_file()` creates the temporary file with `O_CREAT|O_EXCL` under `umask(0)` and mode 0600, then `fchown`s it to the old file's owner and `fchmod`s it to 0600 before any data is written, and renames it over the old file. A new file gets the effective uid (root in the installed tools).
  - Going forward: `make-disk-image.sh` now reads `/etc/shadow` back from every tree-mode image with `debugfs` and fails the build (removing the image) unless it is a regular file owned 0:0 with no group or other bit. Shown failing on 2026-12-06 in the dev container of D-070: a copy of the script without its `chmod 0600` built images with shadow 0640, 0604 and 0660, and each was refused (0600 and 0400 passed). Every console suite also covers it at run time, because each root login is a trusted read of the shadow file: an image with an accessible shadow could not pass any of them. `run-test-login` and `run-test-stage6-system` additionally assert root:root, 0600 and one link after `passwd` (D-083).
- **Evidence:**
  - 2026-12-05, on PR #90's branch (arm64 Mac, x86_64 container, host suites in the TCG test VM of D-070), in QEMU as root (`run-test-libc`): root-owned scratch files are checked. A group- or world-writable, hard-linked or uid-1000-owned passwd, a world-writable group, and a group- or world-readable shadow are refused with `EPERM` and the expected reason. A 0400 shadow is accepted. Root cannot relax the owner. The unfixed library failed 12 of these checks.
  - Same day and setup, on the host: a child process that opts in checks the same rules with its own uid.
  - The real ext4 root (`run-test-userdb-recovery`, boot 1; PR #90's branch 2026-12-05 and this branch 2026-12-06, TCG in the dev container): `login` refuses root and a `slopctl reload` of the `user = alice` unit fails, each with the reason in the journal or on the console, for a group-writable, hard-linked and non-root-owned `/etc/passwd` and a group-readable and hard-linked `/etc/shadow`. `slopuser check` reports each. The unit's console diagnostic failed before this change.
- **Consequences:**
  - An administrator who runs `chmod 644 /etc/shadow` locks every login until it is fixed (through `slop.rescue`, D-077).
  - A root process cannot read a database it knows to be unsafe; `slopuser check` reports why.
  - The directory and symlink limits above remain.

## D-121 — The heap allocator scales with the number of blocks (supersedes part of D-013)

- **Date:** 2026-12-07 · **Status:** accepted; the owner's decisions of 2026-12-07 are
  recorded at the end (amended the same day after the PR #128 review). Amended
  2026-12-11: the free last block is used when it fits (the review finding of
  2026-12-07 on the bounded search), and the owners' answers on PID 1 (point 5 at the
  end). The single-thread restriction is superseded by D-157.
  Numbers D-110 to D-139 are reserved for the effort this belongs to; D-110 to D-120 are
  taken by open pull requests, hence the gap after D-101 on `main`.
- **Problem:** D-013's allocator costs time proportional to the number of heap blocks
  on almost every call, so a program that keeps many allocations live is quadratic. It
  was found through SPAM: parsing a repository targets document of 1,024 entries took
  8.5 s and one of 2,048 took 38 s under Rosetta (branch `stage8-9a-repo-metadata`), and
  the format's 16,384 would take about 40 minutes, so a large or hostile repository
  could stall a client. Where the cost came from (verified in the code, counted with
  the instrumentation below):
  - `malloc`: first fit walks the single list of *all* blocks, live and free, from the
    first one until a free block fits: O(blocks before the first fit), O(all blocks)
    when nothing fits and the heap grows.
  - `free`: marks the block and then calls `coalesce()`, which walks *every* block of
    the heap to merge free neighbours: O(all blocks), always.
  - `realloc`: O(1) when shrinking or growing into a free successor, otherwise
    `malloc` + copy + `free`, so O(all blocks) twice. `calloc` is `malloc`.
  - Debug build: no coalescing; every `malloc`, `free` and `realloc` first walks all
    blocks (`debug_check_free_blocks`) and re-checks every byte of every freed payload,
    then `malloc` walks all blocks again for a first fit. So per call O(all blocks +
    freed bytes).
  Measured (headers examined, `malloc-test scale`, default build): 4,000 small blocks
  allocated and freed in order took 16.0 million visits for 8,002 calls; 64,000 took
  4.10 billion for 128,002 calls (2,000 and 32,000 per call). The package-manager
  pattern (`vector`) went from 115 million to 29.3 billion visits.
- **Options:**
  1. *Keep first fit, make only `free` O(1)* with boundary tags: `malloc` stays
     O(blocks) whenever many live blocks precede the first fit (the SPAM pattern).
  2. *Address-ordered free list* (first fit over free blocks only): `free` must find
     its place in the list, O(free blocks), and a fragmented heap still makes `malloc`
     linear in the free blocks.
  3. *Boundary tags plus segregated free lists with a class bitmap* (chosen): every
     call bounded by a constant, same header size, about 550 more lines than D-013 (`malloc.c` and `malloc-debug.h`: 1,025 against 470).
  4. *A balanced tree of free blocks by size* (exact best fit in O(log n)): more code
     and more metadata to validate, and no measured need.
  5. *Size-class slabs plus `mmap` for large blocks*: changes D-013's one-arena model
     and the ENOMEM behaviour under a limited `brk`; much larger.
- **Choice (option 3), as amended after the PR #128 review (2026-12-07):**
  - *Files:* `sloplibc/src/malloc.c` (the allocator; until 2026-12-07 `stdlib.c`, which
    held nothing else), `malloc-debug.h` (debug-mode checks) and `malloc-test-hooks.h`
    (test-only hooks); both headers are included only by `malloc.c`, so each build is
    one translation unit (the move was proven object-identical in all eight builds).
  - *Header (default build), 32 bytes as before:* magic, payload size, payload size of
    the physically previous block (0 for the first), free flag. No pointers. A free
    block's list links (next, previous) sit in the first 16 bytes of its own payload;
    every payload has at least 16 bytes, so the minimum block stays 48 bytes and the
    overhead per allocation is unchanged: 32 bytes plus rounding to 16. The debug
    header grows from 48 to 64 bytes (the links move into the header so the poison in
    the freed payload stays intact): 16 bytes more per debug allocation.
  - *Free lists:* 171 classes: one per 16 bytes from 16 to 240, then four per power of
    two up to the largest possible payload (below 2^47: class 170). A bitmap of three
    64-bit words marks the non-empty classes; the first non-empty class at or above a
    given one costs at most three word tests and a count-trailing-zeros. `size_class`
    clamps to the table whatever it is given, so no header value can index outside it.
    New free blocks go to the front of their list.
  - *`malloc`:* when the request's own class may hold blocks too small for it (classes
    from 256 bytes up, request above the class's lower bound), its first 8 entries are
    tried; then the first block of the first non-empty class whose blocks all fit is
    taken. Nothing further is searched: a fitting block deeper in the own class is
    passed over and the heap grows instead, except the free last block: when it fits,
    `extend_heap` unlinks it and uses it as it is (2026-12-11). Requests of 64 KiB or
    more are cut from the top of the chosen free block, smaller ones from its bottom.
  - *The free last block (review finding of 2026-12-07, fixed 2026-12-11):* eight
    smaller entries of the request's class can hide a free last block of the same class
    that fits. Before the fix `extend_heap` then extended that block by "request minus
    its size", an unsigned difference that wrapped; the wrapped value failed
    `page_round`, so `malloc` returned ENOMEM with the break unrestricted and room in
    the heap (the debug build, which never extends a free last block, appended a new
    block instead, or returned ENOMEM under a limited break). Now `extend_heap` first
    validates the last block as before (sane header, ends exactly at the heap end), then
    unlinks and returns it when it is free and fits, in both builds; it extends it only
    when it is smaller than the request, so the difference cannot wrap.
  - *`free`:* both neighbours are reached through the boundary tags and merged at once
    when free (default build), so no two free blocks are ever adjacent and there are at
    most (live blocks + 1) free blocks. A merged-away header has its magic wiped. The
    debug build still never merges.
  - *`realloc`:* shrinks in place, giving back the rest only when it exceeds an eighth;
    grows into a free successor; when the block ends the heap (or only a free last block
    follows) and no free block elsewhere fits, grows the heap under it; otherwise moves.
    A block realloc has to grow gets an eighth more than asked (headroom), so a block
    grown in small steps moves or grows only once per eighth of its size; a moved block
    is cut from the top only when it comes from the last block, so it ends the heap and
    grows there next time. Copies use the old block's capacity, as in D-013.
  - *Growth:* the heap grows from its end with `brk(2)` by at least 64 KiB; when that
    fails it retries with just what the request needs, and (default build) a free last
    block is extended instead of leaving a gap. Memory is still never returned.
- **The checking invariant.** No size read from a header is used to compute an address,
  to choose a list or to decide a fit until the boundary information on both sides of
  what is touched agrees: the block's size against the next block's previous-size
  record (or, for the block that ends the heap, `last_block` being that block), and its
  previous-size record against the previous block's size when the previous block is
  touched. Where each header field is read:
  - `free`/`realloc` on a pointer: the magic first (else "not a block"); then
    `header_sane` (size and previous size within the arena) and `next_block` (successor
    agreement) and `prev_block` (predecessor agreement) before anything is changed; a
    free successor's own successor is checked before its size is merged
    (`absorb_next`, realloc's grow path); a free predecessor was checked by `prev_block`.
  - `malloc`: every list entry probed or taken passes `check_listed`: in the arena,
    sane, free, of its list's class, back link matching, and `next_block` (successor
    agreement) before its size decides the fit; this covers the exact-fit and
    no-split paths (`nosplit-exact`, `nosplit-near`). `cut_top`/`split_block` then use
    that checked size.
  - `extend_heap` and realloc's growth at the end: `last_block` must be sane and end
    exactly at the heap end before its size is used, to decide a fit (the free last
    block reused as it is, then unlinked by `bin_remove`) or the growth.
  - `bin_remove`: list neighbours must be free blocks with the magic inside the arena
    and point back before any write (safe unlink); a list walk checks each back link.
  - The debug build's per-call walk uses `check_listed` too.
- **Per-call bound** (headers, list entries and bitmap words examined; copying and
  zeroing not counted): `malloc`/`calloc` at most 24 (3 bitmap words, 8 probes of 2,
  one entry of 2 plus its unlink, the split's successor, a merge of the rest with a free
  successor: 2 + 1; the free last block reused after the probes costs 3 + 16 + 1 for
  its unlink = 20, and its split has no successor to check); `free` at most 5; `realloc` at most 59 (its own 2 checks, 1 for a
  free successor, 3 bitmap words, an allocation with headroom that fails, one without,
  and the `free`); in practice 35 when the heap can grow. No sequence of calls exceeds
  these, including under exhaustion: the price is that ENOMEM can be returned while a
  free block of the request's own class (each smaller than 5/4 of the request's class
  bound) that fits lies beyond the 8 probes. The test asserts at most 64 after every
  call; measured maxima below.
- **Heap bound.** The heap grows only when no free block of a class above the
  request's, none of the 8 probed and not the free last block fits. Every free block is then smaller than 5/4
  of the largest request's class bound, and there are at most (live blocks + 1) of
  them, so: heap ≤ live payload × 9/8 (realloc headroom) + 32 × live blocks +
  (live blocks + 1) × (5/4 × largest request + 48) + 64 KiB. A bounded live set
  therefore bounds the heap; `straddle` and `creep` assert this formula.
- **Measurements** (2026-12-07, `malloc-test`, identical in the build container and the
  test VM; D-013 = D-013's allocator built with the same hooks; "max/call" is the most
  any single call examined):

  | workload | calls | D-013 visits | new visits | new max/call | D-013 heap | new heap |
  |---|---|---|---|---|---|---|
  | fifo 4k / 64k | 8,002 / 128,002 | 16.0 M / 4,096 M | 20,018 / 320,243 | 4 / 4 | 0.52 / 7.91 MB | 0.52 / 7.91 MB |
  | lifo 4k / 64k | 8,002 / 128,002 | 16.0 M / 4,096 M | 20,018 / 320,282 | 4 / 4 | 0.52 / 7.91 MB | 0.52 / 7.91 MB |
  | random 4k / 64k | 8,004 / 128,004 | 18.7 M / 4,778 M | 22,033 / 352,185 | 5 / 5 | 0.59 / 8.43 MB | 0.59 / 8.39 MB |
  | vector 4k / 64k | 28,016 / 448,020 | 115 M / 29,284 M | 107,558 / 1,717,411 | 11 / 11 | 1.51 / 23.33 MB | 1.57 / 24.90 MB |
  | steady 4k / 64k | 8,002 / 128,002 | 5.66 M / 117 M | 25,854 / 432,109 | 20 / 20 | 3.34 / 4.00 MB | 3.15 / 4.06 MB |
  | frag 4k / 64k | 10,004 / 160,004 | 29.0 M / 7,430 M | 27,026 / 432,344 | 5 / 5 | 0.79 / 12.10 MB | 0.79 / 12.08 MB |
  | large 4k / 64k | 8,034 / 128,502 | 12.3 M / 3,988 M | 26,406 / 447,181 | 5 / 13 | 15.1 / 34.5 MB | 15.1 / 44.9 MB |
  | scan 1k / 4k / 16k | 10,010 / 40,014 / 160,014 | — | 43,140 / 172,507 / 689,893 | 20 / 20 / 20 | 3.01 / 11.67 / 45.40 MB | 3.87 / 15.40 / 61.26 MB |
  | straddle 1k / 4k / 16k | 2,002 / 8,002 / 32,002 | — | 5,998 / 31,430 / 138,159 | 6 / 20 / 20 | 0.85 / 1.31 / 1.31 MB | 0.85 / 1.31 / 1.38 MB |
  | creep 1k / 4k / 16k | 2,002 / 8,002 / 32,002 | — | 18,532 / 79,392 / 331,199 | 20 / 20 / 20 | 7.45 / 12.05 / 12.23 MB | 7.30 / 11.71 / 12.17 MB |
  | ladder 1k / 4k / 16k | 3,001 / 12,001 / 48,001 | — | 8,417 / 31,794 / 126,257 | 8 / 8 / 11 | 0.13 / 0.20 / 0.67 MB | 0.13 / 0.26 / 0.55 MB |

  `scan` is the review's adversary: n blocks of 1,264 bytes freed, n of 1,024 freed on
  top of them in the same class, larger free space used up, then n requests of 1,264.
  The first-round allocator examined 1,006 / 4,006 / 16,006 headers in one call there;
  now 20, and the heap grows instead (1.28–1.35 times D-013's). `straddle` (1,024 live
  blocks replaced by alternately 1,024 and 1,264 bytes) and `creep` (64 live blocks of
  64–128 KiB creeping up) aim at the "pass over deeper own-class blocks" rule with a
  bounded live set: their heaps stay at D-013's and well within the bound above.
  `ladder` (one block grown by 16 bytes per call between short-lived 16-byte blocks)
  reached 6 to 10 times D-013's heap before the headroom and growth-at-the-end rules.
  The large-block trace (`large`) uses 30 % more heap than D-013 at 64,000 (44.9 against
  34.5 MB; equal at 4,000), the figure the owner accepted. The differential traces peak
  at 22–31 per call. Rust (`malloc-scale-rust`, 1,024 / 2,048 / 16,384 / 131,072
  entries): 68,402 / 122,714 / 1,034,824 / 8,770,309 visits, at most 9 in one call;
  D-013: 50.1 M / 200 M / 12.8 G / not run. Wall clock in the container under Rosetta,
  same program, for the record only: D-013 130 ms / 352 ms / 19.4 s, new 68 ms / 72 ms
  / 78 ms and 224 ms for 131,072 entries.
  Debug build (2,000 blocks; visits and freed bytes re-checked): the re-checked bytes
  are as in D-013 (fifo 214 MB, vector 1.5 GB, large 36.8 GB; every call re-checks every
  freed byte, compared eight at a time); visits are now O(free blocks) per call, with a
  successor check per free block.
- **What stays as in D-013:** single-threaded; one arena grown with `brk(2)`; 16-byte
  payload alignment; `malloc(0)` returns NULL; `free(NULL)` is a no-op; an invalid
  `free()` (outside the arena, misaligned or without the magic) and a second `free()`
  of a block are silent no-ops in the default build; `calloc` zeroes and checks the
  product for overflow; `realloc(NULL, n)`, `realloc(p, 0)`, the old block untouched when
  `realloc` fails; ENOMEM with `errno` under a limited `brk`; memory is never returned to
  the kernel; the 32-byte default header; every detection of the debug build (canary
  overwrite, double free, write into freed memory, `realloc` of a freed pointer, invalid
  free), each aborting with its diagnostic and status 134; `malloc-debug-test.sh`'s
  assertions (two modes added: a write to the first and to the last byte of a freed
  payload).
- **What changes (caller-visible only for misuse, corruption or exhaustion):**
  - Detected corruption ends the process in the default build too (decided by the owner).
  - `realloc` of a block that was already freed ends the process with
    "realloc of freed memory" and status 134 (the owner's decision; until this round it
    returned EINVAL). "Already freed" is recognised by the block's free flag after its
    magic, its header and both neighbours' boundary tags have passed the checks. A
    pointer that is not a block (outside the arena, misaligned, no magic) still gets
    EINVAL from `realloc` and a silent no-op from `free` (D-013); that includes a freed
    block that has since been merged into the block before it, whose magic was wiped:
    it cannot be told apart from any other non-block pointer. The debug build, which
    never merges, has always aborted here; both builds now agree.
  - If something other than the allocator moves the program break, further growth
    fails with ENOMEM (accepted by the owner).
  - Under exhaustion `malloc` may return ENOMEM although a fitting block of the
    request's own class lies beyond its 8 probes (see the per-call bound); never when
    that block is the free last block (2026-12-11).
  - `realloc` keeps up to an eighth of headroom; a shrink by less than that gives
    nothing back.
  - Placement differs from address-ordered first fit; one `libc-test` check assumed it
    and now verifies its premise (first round).
  - The debug header is 64 bytes instead of 48.
  - The allocator no longer reads memory outside its arena to check an invalid
    pointer (D-013 read the 32 bytes before any pointer passed to `free`).
- **Security analysis** (probes in `malloc-test-probe.c`, run against D-013's
  allocator, the first round of this PR and the current code; "detected" means the
  diagnostic and status 134 at the next call that touches the damaged header):
  - *Overflow of 1, 8, 16, 17 or 32 bytes of zeros or of 'A's from one block into the
    next, in use or free* (20 cases). D-013: 14 went unnoticed with no overlap; two
    (16 and 17 bytes of 'A's into a free block) gave a block overlapping live data; 17
    zero bytes (into a live or a free block) made the allocator walk without end (no
    result within the probe's 20 s limit); 32 'A's (live or free) crashed with SIGSEGV.
    The first round and now: all 20 detected, no overlap.
  - *One forged size, magic intact, no addresses known* (`size-inside`, `size-skip`,
    `end-size`, `free-grow`, `nosplit-exact`, `nosplit-near`, `realloc-merge`, the last
    block's size: `last-shrink`, `last-grow`, sizes just past the arena) and *one forged
    previous size* (`prev-size`, `prev-skip`, `prev-past-start`): D-013 gave an
    overlapping block in five, crashed in three and noticed nothing in the rest; the
    first round still gave an overlap in six and crashed in one (`last-grow` wrote past
    the heap end); now all are detected.
  - *A consistent forger*: an overflow that rewrites a whole header together with the
    matching boundary record beyond it. Kept inside the damaged block (`forge-small`):
    no overlap. Spanning the next block (`forge-large`: q's header, r's header as it
    was, t's previous size; 216 bytes written, layout known, no addresses): the
    allocator hands out a block that overlaps the live block r, undetected. D-013 under
    the same probe crashed; but D-013 also let a 24-byte overflow that forges one header
    with a `next` pointer make `malloc` return an arbitrary address outside the heap (a
    scratch probe of D-013's layout returned a static variable's address).
  - *Write after free of a free block's list links*: without addresses (zeros, 'A's):
    zeros change nothing (no overlap), 'A's are detected. With heap addresses and two
    attacker-controlled blocks around a victim (`uaf-forge`: the link points at a fake
    free block whose size reaches a forged boundary record in the second block): the
    allocator hands out a block overlapping the victim, undetected, inside the arena.
    (D-013 keeps its links in the header, not the payload, so that probe does not apply
    to it; its header pointer is the arbitrary-address case above.)
  - *What holds:* no pointer the allocator follows, writes through or returns lies
    outside [heap start, heap end): every computed address and every list link is
    checked against the arena first. Overflows of the kinds above that do not rewrite
    consistent boundary information are detected. What does not hold: a forger who
    rewrites consistent headers (216 bytes here) or who knows heap addresses and
    controls block contents can obtain an overlapping block inside the arena. There is
    no secret cookie; this is hardening, not a guarantee (AGENTS.md §8a).
  - *Cost:* the checks are part of the visit counts above. `malloc.o` is 5,079 bytes of
    code and 1,424 bytes of zero-initialised data (D-013's `stdlib.o`: 1,446 and 16), so
    each of the 12 runtime binaries that link the allocator (getty, login, passwd,
    slopbox, slopctl, slopinit, sloplog, sloplogd, slopnet, slopsh, slopuser, spam) has
    3,633 bytes more code (about 43.6 KB in all) and 1,408 bytes more zero-initialised
    data per process (no file space). Computed from the objects, not by relinking.
  - *Defined behaviour:* addresses are compared as integers (`unsigned long`), never as
    pointers into different objects; a pointer passed in is converted to a header
    address with integer arithmetic and checked against the arena before it is
    dereferenced; headers are only accessed through the `block` type at 16-byte
    aligned addresses; the list links, which share bytes with the program's data, and
    the debug poison words are read and written with `__builtin_memcpy`, which GCC
    inlines as plain loads and stores (still a builtin under `-fno-builtin`; the object
    calls `memcpy` only from `realloc`). Size arithmetic is bounded: requests above the
    user address space fail with ENOMEM before any sum, every size read from the heap is
    checked against the arena before it is added, and `size_class` clamps. The UBSan
    builds run every workload, the differential traces and every probe without a trap.
- **Tests** (all in `make check` through `malloc-test-run` and `malloc-debug-run`; work
  is counted, not timed, D-081): see TESTING.md. The instrumented build counts visits
  per outermost call (public entry points renamed by function-like macros in the test
  build only); the script checks with `nm` that none of the four libraries contains it.
  History: the first-round tests and the review-round tests were committed before their
  fixes; before this round's fix the per-call checks failed on `scan` (1,006 to 16,006
  in one call), `ladder` exceeded twice D-013's heap, and eight corruption probes
  overlapped, crashed or returned EINVAL. Of the review's 18 mutants, the four that
  survived (M10 a header bound loosened by 32 bytes, M13 the debug poison check skipping
  the last 8 bytes, M15 unbounded own-class probes, M18 `next_block` without the
  boundary-tag comparison) now fail: M10 in `size-past-end16`/`32` (wrong diagnostic),
  M13 in `malloc-debug`'s `uaf-last`, M15 in `scan` (per-call budget), M18 in
  `size-skip`. The free-last-block case (`malloc-test tail unlimited|pinned`, all four
  builds) was committed before its fix and failed on the unfixed allocator: the default
  and UBSan builds returned ENOMEM (errno 12) in both modes, the debug builds grew the
  heap by 65,536 bytes (unrestricted) or returned ENOMEM (pinned break).
- **Evidence (review round, 2026-12-07, arm64 Mac: build container, test VM and QEMU
  under TCG):** `malloc-test-run` and `malloc-debug-run` PASS in the container and in the
  test VM as root; `libc-test-run` PASS in all four builds in the test VM as an
  ordinary user (127 s) and as root (129 s; the usual `finit_module` SKIP);
  `make run-test-libc` and `make run-test-libc-ubsan` (`TIMEOUT=300`) PASS (10 s each);
  `ubsan-trap-run` PASS in the container; `slopsh-test` PASS (171 tests) and
  `spam-unit-run` PASS (3,113 checks) in the VM; `-fanalyzer` clean on `malloc.c` (four
  builds), `malloc-test.c`, `malloc-test-probe.c` (with its two documented exemptions)
  and `malloc-debug.c`; Clippy clean on `malloc-scale-rust`. The file move was checked
  object for object (eight builds) and with identical suite output. Not run locally:
  `make check`, `make run-tests`, `repro-check`, the full `make analyze` (CI).
- **Evidence (free last block, 2026-12-11, build container on the arm64 Mac, after
  merging `main`):** `malloc-test-run` FAIL before the fix with exactly the eight new
  `tail` runs failing, PASS after it; every other line of its log (each workload, the
  Rust test, each differential trace, in all four builds) is identical before and
  after, so the measurements and maxima above are unchanged; the reused last block's
  call examined 20 in the default and UBSan builds (41 in the debug builds, which walk
  every free block). `malloc-debug-run` PASS; `-fanalyzer` clean on `malloc.c` (default
  and debug), `malloc-test.c`, `malloc-test-probe.c` and `libc-test.c` (debug), run
  through `scripts/analyze.sh` with `ANALYZE_ROOTS`. Not run locally: `libc-test-run`,
  `make check`, `make run-tests`, `repro-check`, the full `make analyze` (CI).
- **Consequences:** still not thread-safe; memory is never returned to the kernel; the
  debug build remains O(freed bytes) per call by design. The consistent-forger and
  known-address residuals above remain.
- **The owner's decisions (2026-12-07, relayed by the project member who forwards them;
  the owner's wording):**
  1. Detected heap corruption in the normal build: "the process prints the message and
     exits with status 134" (as implemented). Confirmed. What callers see: the
     allocator calls `_exit(134)`, so the parent sees a normal exit with status 134, not a
     death by SIGABRT; shells and slopinit report an exit code, not "Aborted". The debug
     build has always exited this way; it is the same `heap_fatal` path. Reviewer's note:
     it only earns its keep with the boundary checks of this round in place.
  2. `realloc` of a block that was already freed: "treated as corruption: the message and
     exit 134". Implemented in this round (it returned EINVAL before); the reviewer had
     recommended the same, since in practice it is a use after free.
  3. A moved program break makes further growth fail with ENOMEM: accepted.
  4. Workloads with very large blocks may use up to about 30 % more heap: accepted. The
     figure after this round is the same: `large` 44.9 MB against D-013's 34.5 MB (30 %);
     the new adversarial traces stay within 1.35 times (`scan`).
  5. Because detected corruption ends the process, "code running as PID 1 does not
     allocate" becomes a project rule (ARCHITECTURE.md §2). **Finding:** it does allocate
     today. `slopinit` links the allocator and calls it in PID 1: `logfwd.c` mallocs and
     frees every journal record it forwards from a service's output, `main.c` calls
     `setenv` for the default environment (sloplibc copies `environ` to the heap), and
     unit loading calls `opendir`, `slop_config_parse_file`, `getpwnam` and `getgrnam`,
     which allocate in sloplibc (`supervise.c`'s `setenv`/`initgroups` run in the forked
     child and do not count). So a detected heap corruption in PID 1 ends PID 1 and the
     kernel panics. The premise "it does not today" was wrong; no build-time check was
     added, because it would fail now; making slopinit allocation-free (a fixed record
     queue, environment and unit loading without the heap) is a separate task in
     STATUS.md.
     *The owners' answers (relayed by the project member who forwards the owners'
     decisions, 2026-12-11):* until slopinit is allocation-free, a heap corruption
     detected in PID 1 "ends like every other process (the system stops)": no exception
     for PID 1, which is what is built. Making slopinit allocation-free (a separate pull
     request in `slopinit`): "Do it now". That work has not been started.

## D-125 — `ioctl_int` for virtual-terminal requests that take an integer

- **Date:** 2026-12-10 · **Status:** implemented (display workstream, phase G1a).
- **Problem:** D-055 fixed `ioctl(fd, request, void *arg)` because every existing caller
  passed a pointer. The virtual-terminal requests `KDSETMODE` and `VT_ACTIVATE` take a
  mode or number as an integer value, not an address; passing a pointer would hand the
  kernel the pointer's value.
- **Options:** change `ioctl` to a variadic function; cast an integer to a pointer at
  each call site; add a second named wrapper for integer arguments.
- **Choice:** add `int ioctl_int(int fd, unsigned long request, unsigned long arg)`.
  `ioctl` keeps its pointer contract. `slopgfx` uses `ioctl_int` for `KDSETMODE` on
  `/dev/tty0` to enter `KD_GRAPHICS` and restore `KD_TEXT`.
- **Why:** this keeps the common wrapper type-safe and makes the unusual calling
  convention explicit at the call site instead of hiding a pointer/integer cast.
- **Evidence (2026-12-10):** `libc-test` passes on the host and in QEMU with `ioctl_int`
  returning `EBADF` for a bad descriptor and `ENOTTY` for a regular file, and
  `run-test-gfx` uses `KDSETMODE` successfully in the booted guest.
- **Consequences:** there are two ioctl entry points, and a future caller must choose
  the one matching the request's argument type. Neither accepts variadic arguments.

---

## D-153 — Shared aligned allocation for C and Rust

- **Date:** 2026-12-14 · **Status:** accepted; supersedes the over-aligned allocation
  part of D-065.
- **Problem:** Rust stored a private base pointer before each over-aligned object.
  A POSIX caller must be able to pass the returned pointer directly to `free`.
- **Choice:** implement `posix_memalign` in the D-121 heap. Above 16 bytes, reserve
  space for a free prefix and alignment padding, split at the aligned user address
  (including the debug guard offset), and return unused space to the bins. This
  costs some extra space during placement but keeps ordinary headers, guard checks
  and `free` instead of adding a second pointer format or mapping each object.
  A valid zero-size request returns NULL successfully. Errors leave the output
  and errno intact. Rust still grows over-aligned blocks by allocating, copying
  and freeing because plain `realloc` need only preserve 16-byte alignment.

---

## D-154 — Initial-thread static TLS on x86_64

- **Date:** 2026-12-14 · **Status:** accepted for Slopinux static ET_EXEC;
  D-156 extends the initial-thread design to private workers.
- **Problem:** local-exec thread-local variables require a thread pointer before
  their first access. Linux supplies ELF metadata but no userspace TLS runtime.
- **Choice:** use the kernel's `AT_PHDR`, `AT_PHENT` and `AT_PHNUM` at startup,
  not linker-specific section symbols. With no `PT_TLS`, leave FS alone.
  For one GNU ld aligned TLS segment, use an anonymous zero-filled mapping,
  copy only the file-backed prefix from a readable load segment, and keep it
  for process lifetime. No ordinary heap allocation or `errno` before FS setup.
- **Layout:** x86_64 variant II. Place the template at the thread pointer minus
  `p_memsz` rounded up to `p_align`; the thread pointer itself is aligned to
  at least 16 and contains its own address at offset zero. Use `ARCH_SET_FS`.
  This supports both a single `.tbss` byte and over-page alignment. No dynamic
  modules, DTV, shared libraries, secondary threads or TLS destructors.
- **Errors:** reject inconsistent metadata, unsupported alignment, length
  overflow and syscall failures before `main`. Attempt a raw diagnostic and
  `_exit(127)`; process exit also releases a mapping if setting FS failed.
  The inputs are the running executable's kernel-provided headers, not ELF
  files supplied by callers.

---

## D-155 — One thread-local errno slot for C and Rust

- **Date:** 2026-12-14 · **Status:** accepted for the D-154 static runtime.
- **Problem:** a process-global `errno` shares errors across TLS contexts.
  Rust's `extern` data declaration cannot access a C TLS object as ordinary data.
- **Choice:** C's `errno` is a writable macro dereferencing `__errno_location()`.
  The function returns the address of a private `_Thread_local int`. Rust calls
  the same accessor on every read and write instead of caching an address or
  defining a second slot. Unknown-number `strerror` formatting also uses TLS.
  The raw syscall convention is unchanged.
- **Consequences:** rebuild objects referencing the old global symbol; even
  `slophello` now needs a TLS image. No calls that use errno before FS setup.
  A fork inherits the caller's error value; a newly initialized TLS image starts
  at zero. This does not make the allocator or other shared libc state thread-safe.

---

## D-156 — Internal joinable workers with guarded stacks and static TLS

- **Date:** 2026-12-14 · **Status:** accepted, internal only; extends D-154.
  D-157 supersedes the restriction on heap use. D-158 adds key destructors.
- **Problem:** a second thread must start with a fresh TLS image, a different
  stack and a way to return without terminating the process. The ordinary
  syscall wrapper returns through its caller's stack. The namespace `slop_clone`
  deliberately creates processes and cannot serve this purpose.
- **Choice:** separate TLS image preparation from setting FS. Map a 256 KiB
  stack above an inaccessible page and pass the new thread pointer to
  `clone` with `CLONE_SETTLS`. An x86_64 trampoline enters C on the new
  stack and uses `exit`, not `exit_group`. No heap or global thread registry.
- **Ownership:** one creator, one stable zeroed handle, one join. The kernel
  sets the TID before the worker runs and clears it on exit. Never write the
  returned ID back over a possible zero. Wait on this word with shared
  `FUTEX_WAIT` (kernel wake on clear), rechecking after races and interrupts.
  A separate release/acquire flag publishes callback writes. Only after both
  events may the creator reclaim TLS and stack and reuse the handle.
- **Failed launch (#281, 2026-12-17):** no worker exists to join. Attempt
  both unmaps independently, clear the handle and return the launch error.
  A mapping the kernel refuses to unmap can remain until process exit.
  A failed join instead retains ownership so the caller can retry.
- **Limits:** no public pthread interface, cancellation, detach, TLS destructors
  or general thread safety. Internal callbacks must return normally, not retain
  pointers into worker storage, and avoid the heap, stdio and other shared state.
  The Rust callback bridge lives only in the test fixture. D-163 and D-164
  supersede the lifecycle limits and remove that bridge.

---

## D-157 — Private futex mutex for the shared heap

- **Date:** 2026-12-14 · **Status:** accepted; amends D-121 and D-156.
- **Problem:** independent TLS does not isolate a shared `brk` arena. A worker
  could observe a half-updated free list, and a process copy could inherit a
  lock owned by a thread that does not exist in the child.
- **Choice:** one non-recursive, process-private mutex per arena rather than
  per-bin locks or thread-local caches. The fast path uses acquire CAS (0 to 1).
  Slow contenders exchange 2, sleeping only if still contended. An unlock
  releases to 0 and wakes one private futex waiter if it replaced 2. A woken
  winner keeps state 2 so other sleepers get a turn. Retry interruptions and
  value races; unexpected futex errors terminate rather than access unlocked
  metadata. There is no fairness guarantee.
- **Boundaries:** `malloc`, `free`, `realloc` and `posix_memalign` lock once;
  internal release and allocation never reacquire. `calloc` zeroes its own
  unpublished allocation after `malloc` returns. Both `fork` and namespace
  `slop_clone` hold the lock over process copying and release on both sides.
  This protects only the arena. No async-signal safety, general pthread API,
  or synchronization of stdio, environment or other shared libc state.
- **Cost:** one lock serializes heap metadata and moving realloc copies. D-121
  bounds metadata visits, not elapsed time under contention. Test builds
  record visits inside the critical section.

---

## D-158 — Thread-specific keys and worker exit destructors

- **Date:** 2026-12-14 · **Status:** accepted for the key subset of `pthread.h`.
- **Problem:** Rust and C callbacks need per-thread values with cleanup before
  join. Deleting a key must invalidate associations even in other live threads.
- **Choice:** 128 process-wide slots protected by a private mutex. An unsigned
  key combines slot and generation; retire a slot before generation wrap.
  Static TLS stores a key and pointer per slot (2048 bytes per thread on
  x86_64 when linked). This avoids allocation on lookup, a thread registry
  and scanning foreign TLS on deletion. Fork paths lock keys before the heap
  and release in reverse order.
- **Lifetime:** on normal worker return, clear a binding only when dispatching
  its destructor, before invoking it outside the mutex. Keys without a destructor
  remain readable throughout teardown (#281). Revisit bindings for at most four
  passes. Publish completion afterwards. Deletion or replacement never invokes
  cleanup; callers manage the displaced value and must coordinate deletion
  with any destructor already selected for dispatch. Process exit is not worker
  return. This does not implement native Rust TLS destructors, `pthread_exit`,
  cancellation or public thread creation.

---

## D-159 — Per-thread token and calendar results with a locked zone cache

- **Date:** 2026-12-14 · **Status:** accepted; supersedes the relevant storage
  choices in D-014 and D-016.
- **Problem:** a worker could redirect another thread's `strtok` cursor,
  overwrite `gmtime` and `localtime` results, and change `tm_zone` even for
  caller-owned `localtime_r` output when reloading the process zone.
- **Choice:** delegate `strtok` to `strtok_r` with a TLS cursor. Use separate
  TLS calendar results and copy names into the caller thread's storage. Keep
  distinct slots for standard and daylight rules and preserve TZif string
  offsets (including suffix sharing). UTC is a literal. Do not copy the large
  transition arrays or 64 KiB file buffer into each thread.
- **Synchronization:** hold a private mutex for `tzset`, `localtime_r` and
  the entire `mktime` search including its final conversion. Internal helpers
  never reacquire it. Both process-copy paths lock zone, keys, then heap.
  Open zone paths nonblocking and check the opened descriptor for a regular
  file before reading, so a FIFO cannot stall the lock waiting for a peer (#281).
- **Limits:** copy names before thread exit or a conversion with different
  rules on that thread. Applications must still serialize environment writes
  with lookups and direct reads of `tzname`, `timezone` and `daylight` with
  updates. `strtok_r` remains necessary for nested scans in a single thread.

---

## D-160 — Locked environment and one retained lookup per thread

- **Date:** 2026-12-14 · **Status:** accepted; extends D-016 and D-159.
- **Problem:** a lock around `getenv` alone cannot stop a writer from freeing
  the returned string after unlock. Copying on lookup can fail under memory
  pressure and breaks pointer comparisons in `slopsh`; keeping every obsolete
  value forever makes memory use depend on the entire write history.
- **Choice:** serialize lookups, updates and ownership metadata. A TLS record
  per reader links its last managed entry into a list under the environment
  mutex. On removal, transfer responsibility for freeing the string to one
  reader; on release, pass it to another reader of that string or free it.
  At most one obsolete string per reader is retained. Lookup and removal
  need no allocation, at the cost of scanning readers. Release after key
  destructors and before join. Fork and namespace clone lock zone, environment,
  keys, heap in that order. The child drops absent readers after unlocking the
  heap, retaining its own lookup.
- **Contract:** the latest `getenv` result survives libc writers until this
  thread calls `getenv` again (even a miss) or exits. Copy for longer use.
  Internal queries do not consume that guarantee. Direct `environ` traversal
  still requires excluding writers; caller-provided arrays and strings remain
  caller-managed. Rust's pointer accessor locks the read, not dereferences.
- **Time zones:** snapshot both `TZ` and the effective `TZDIR` under one
  environment lock and release before any file I/O. Either can invalidate
  the cache. An oversized directory fails relative lookup without truncation.

---

## D-161 — Thread-local account lookup results and process-wide trust policy

- **Date:** 2026-12-14 · **Status:** accepted; amends D-047, D-076 and D-077.
- **Problem:** a lock around the parser would not keep an earlier caller's
  record, strings, group members or diagnostic alive after the lock is released.
  Making the trust switch local would let workers miss a process requirement.
- **Choice:** keep the three record types, group member arrays, failure record
  and three heap buffer pointers plus the shadow byte count in static TLS. Each lookup still reads the
  whole file and invalidates only this thread's result for that database.
  The one MiB bound applies per database per thread; file contents are not
  preallocated in TLS. Free all three buffers after key destructors and before
  publishing worker completion, including after failed parsing. Keep the
  pointers and cleanup in a separate object so thread teardown alone does
  not link the parsers. Callers must copy results before worker return.
- **Shadow lifetime (#281, 2026-12-17):** wipe the full input length with
  volatile stores before freeing any shadow copy, including partial reads,
  validation, replacement and teardown. Growth allocates and copies before
  wiping the old block; `realloc` could free it internally. Parsing inserts
  NULs, so string length cannot measure the data to erase.
- **Trust:** publish the process-wide enabled bit and 32-bit owner in a single
  atomic word. Each file check reads one snapshot. Effective uid zero still
  requires root ownership regardless of the switch. Set policy before
  dependent reads; changes do not retroactively invalidate returned results.

---

## D-162 — Per-stream stdio locking and fork handling

- **Date:** 2026-12-14 · **Status:** accepted; extends D-015.
- **Problem:** shared writes could mix the pieces of one formatted record,
  while flush-all could walk a freed stream. One global I/O lock would let
  an input wait block unrelated output, including a write that can unblock it.
- **Choice:** one private mutex per stream. Hold it over a complete operation,
  including all formatted fragments or the newline in `puts`. The prompt path
  nests stdin then stdout. The registry mutex protects insertion, removal and
  flush-all traversal. Under it, skip non-writing streams via atomic state,
  then try each lock and recheck direction on contention and acquisition.
  A blocked output flush holds the registry, so `fork`, `fopen` and `fclose`
  in other threads can also wait for that output.
  Complete direct uses before `fclose`; it flushes first, then takes registry
  and stream locks before unlinking, and frees only after unlocking.
- **Process copy:** take the registry before zone, environment, keys and heap.
  Do not acquire every stream mutex. Before first use, stdio atomically
  publishes a child hook. Only in the child, discard the buffers of busy
  streams, set the error indicator and reset orphaned locks. Idle locks and
  the parent are untouched. This does not synchronize shared descriptor
  offsets or make stdio async-signal-safe. The exit flush hook also uses
  atomic publication, retaining the optional link dependency of D-015.

---

## D-163 — Serialized process exit and static TLS destructors

- **Date:** 2026-12-15 · **Status:** accepted; extends D-016 and D-158.
- **Problem:** process handlers share a stack, but Rust TLS objects require
  per-thread cleanup. Holding a registry lock across a callback deadlocks if
  it registers another callback. A pthread key alone has a four-pass limit
  and does not provide reverse registration order.
- **Choice:** protect `atexit` push, pop and the final registration cutoff
  with a mutex. One process exit owner runs callbacks outside it. A recursive
  exit continues the remaining stack; other callers wait for `exit_group`.
  A fork child forgets an absent owner. Preserve the 32-handler limit.
- **Static ABI:** `__cxa_thread_atexit_impl` pushes a heap node on this
  thread's TLS stack or fails with -1. No DSOs can unload. Pop and free
  before calling, including registrations from a destructor. On thread exit
  drain TLS, then pthread keys, then any newly registered TLS callbacks,
  before releasing libc buffers. `exit` drains only the calling thread's TLS
  before process handlers and stdio. `_exit` bypasses cleanup.

---

## D-164 — Public x86_64 pthread lifecycle, join ownership and detached teardown

- **Date:** 2026-12-15 · **Status:** accepted for R3; extends D-156.
- **Problem:** public handles cannot borrow the creator's stack. Both joining
  and detaching must work after a fast return, without dereferencing stale
  pointers or unmapping a stack that is still in use.
- **Choice:** monotonically assigned unsigned-long IDs with a locked registry
  of heap records. Fail closed on ID wrap. Reserve one joiner, unlock before
  the kernel wait, then remove the record after successful reclamation.
  The public default is a 2 MiB stack plus a 4 KiB guard. Check sizes and
  round each up independently to pages; zero guard is an explicit opt-out.
  The private fixture API retains its 256 KiB stack.
- **Detach:** if teardown has already selected the join path, the detacher
  collects the result itself. Otherwise the worker unlinks its record, blocks
  signals and disables the kernel clear-TID address before freeing the record.
  A register-only x86_64 tail unmaps TLS and stack then exits the thread.
  Returning from a worker and `pthread_exit` share cleanup. The final live
  thread calls `exit(0)` and stays counted while running callbacks, which
  can create and join workers. Returning from `main` terminates the process.
- **Credentials:** `setuid`, `setgid` and related setters affect only the
  calling thread. Drop privileges before starting workers; existing peers
  retain their credentials.
- **Fork:** registry lock order is streams, exit callbacks, zone, environment,
  thread handles, keys, heap. The child retains only the caller's identity;
  other handles are invalid. It does not walk and free other threads' copied
  stacks, TLS or heap allocations; those copies persist until exec or exit.
- **Scope:** handle operations target threads created by `pthread_create`.
  No cancellation, unwinding, custom stack addresses, scheduling attributes
  or general POSIX thread compatibility. Return normally from Rust callbacks:
  direct `pthread_exit` does not unwind Rust stack locals. Integration with
  upstream `std` and its actual TLS registration path is R5.

---

## D-165 — Returning x86_64 signal handlers and alternate stacks

- **Date:** 2026-12-15 · **Status:** accepted; supersedes the disposition-only
  restriction of D-030. Existing event loops still use signalfd.
- **Problem:** a synchronous stack fault cannot wait for an event loop.
  Rust 1.96 `sys/pal/unix/stack_overflow.rs` needs a fault address, a working
  signal stack and the usable stack boundary. Blocking I/O must expose EINTR.
- **Choice:** retain the native eight-byte mask. Translate `sigaction` to the
  kernel layout, install an internal `rt_sigreturn` assembly trampoline and
  hide `SA_RESTORER` on readback. Accept `SA_SIGINFO`, `SA_ONSTACK` and
  `SA_RESTART`; reject unknown bits. Expose the sender and synchronous fault
  variants of x86_64 siginfo. `raise` targets this thread via tgkill.
- **Ownership:** the caller installs a `sigaltstack` per thread, keeps it alive
  until disabled and uses only async-signal-safe operations in handlers.
  `pthread_getattr_np` reports the current worker's actual page-rounded usable
  stack and guard separately. `pthread_attr_t` gains a query-only base pointer;
  rebuild C and Rust together. Return EOPNOTSUPP for peers and the initial
  stack: neither RLIMIT_STACK nor the current stack pointer gives its exact
  low boundary. The port must handle an unknown main-thread guard.

---

## D-166 — Native Unix I/O, process, path and lookup contract for Rust

- **Date:** 2026-12-15 · **Status:** accepted for R4.
- **Problem:** Rust's Unix platform layer has multiple OS-specific branches.
  A static Slopinux target needs one tested route, not every GNU alias.
- **Choice:** one syscall per vector or positional operation, with native
  signed 64-bit offsets, short counts and EINTR visible. Use the `fork` +
  child setup + `execvp` path, not `posix_spawn`. Lock the environment across
  PATH search and exec; default `/bin:/usr/bin`, empty entry means current
  directory. Preserve EACCES across misses. ENOEXEC is returned directly:
  no implicit shell. `execvp` is not async-signal-safe.
- **Paths:** `realpath` walks components without requiring procfs. Resolve
  symlinks before `..`, cap expansion at 40 links and 4096 bytes including
  NUL. NULL output transfers a heap string. This is path formatting, not
  protection against concurrent filesystem changes.
- **Lookup:** adapt the existing D-074 hosts/DNS resolver, not a second
  implementation. A list owns its socket addresses; `freeaddrinfo` frees it.
  Limit 64 addresses, TCP/UDP, IPv4/IPv6, numeric service or NULL. No service
  database, canonical names, scope IDs or address sorting. Return EAI codes,
  with errno for EAI_SYSTEM. The default resolver trust limits still apply.
